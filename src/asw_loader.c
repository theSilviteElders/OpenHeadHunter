#include <ctype.h>
#include "asw_loader.h"
#include "glow_draw.h"
#include "ahf_manager.h"
#include "aob_loader.h"
#include "morph_anim.h"
#include "kamui2.h"
#include "camera.h"
#include "object.h"
#include "asb_level.h"
#include "hull_world.h"
#include "positional_audio.h"
#include "lighting.h"
#include <GL/gl.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

static int buf_read(void *dst, int size, int count, const uint8_t *buf, int *offset, int total)
{
    int needed = size * count;
    if (*offset + needed > total) return 0;
    memcpy(dst, buf + *offset, needed);
    *offset += needed;
    return 1;
}

static float read_float(const uint8_t *data, int *off, int total)
{
    float v = 0;
    buf_read(&v, 4, 1, data, off, total);
    return v;
}

static int parse_name_tag(const uint8_t *data, int offset, int total,
                           char *out, int out_max)
{
    uint16_t len = 0;
    if (!buf_read(&len, 2, 1, data, &offset, total)) return offset;
    if (len == 0) { if (out && out_max > 0) out[0] = '\0'; return offset; }
    int copy = len;
    if (copy > out_max - 1) copy = out_max - 1;
    if (offset + len > total) copy = total - offset;
    if (out && copy > 0) {
        memcpy(out, data + offset, copy);
        out[copy] = '\0';
    }
    offset += len;
    return offset;
}

static int is_mesh_subtag(uint32_t tag)
{
    switch (tag) {
    case TAG_POIN: case TAG_SIND: case TAG_UVVE:
    case TAG_TEXT: case TAG_SURS: case TAG_SLEN:
    case TAG_FILT: case TAG_BILI: case TAG_SURE:
    case TAG_ARGB: case TAG_EEOF: case TAG_RADI:
    case TAG_BBOX: case TAG_ALPA: case TAG_POS_:
    case TAG_LMAP: case TAG_SURF: case TAG_IND4:
    case TAG_OBJE: case TAG_3DTM: case TAG_TEXA:
    case TAG_MATR: case TAG_2DOB: case TAG_OMNI:
    case TAG_COLO:
        return 1;
    default:
        return 0;
    }
}

static int find_mesh_subtag(const uint8_t *data, int offset, int total)
{
    for (int i = offset; i < total - 4; i++) {
        uint32_t tag;
        memcpy(&tag, data + i, 4);
        if (is_mesh_subtag(tag) || tag == TAG_OBJE || tag == TAG_EEOF)
            return i;
    }
    return -1;
}

/* Read one TEXA block into the model and attach it to the open surface.
 *
 * Both inline-mesh parsers in this file used to scavenge null-terminated
 * strings out of TEXA until something looked like a tag. `aob_parse_texa()`
 * (aob_loader.c) reads the real format the ROM's FUN_8c0c098c defines; this
 * wrapper is only the model-side bookkeeping, shared so the two call sites
 * cannot drift apart. Returns the offset past the block, or -1.
 *
 * `offset` points just past the TEXA tag. */
static int asw_take_texa(const uint8_t *data, int offset, int end, AOBModel *model)
{
    AOBTexAnim *anim = (model->texa_anim_count < AOB_MAX_TEXA_ANIMS)
                     ? &model->texa_anims[model->texa_anim_count] : NULL;
    int next = aob_parse_texa(data, offset, end, anim);
    if (next < 0) return -1;
    if (anim && anim->frame_count > 0) {
        int ai = model->texa_anim_count++;
        /* (2025) the OPEN surface, i.e. the last one, as for TEXT.  This asked
         * surf_fill_cursor, which the inline parsers never move: 0 for good, so
         * the animation of a later surface landed on the first.  On E2_HQ_4 the
         * wet roof (surface 9 of Walls_building, rainframes0000..5) stayed
         * without any texture and the wall got the rain.
         * HH_TEXA_SURF_OLD=1 = alt. */
        static int cur = -1;
        if (cur < 0) { const char *v = getenv("HH_TEXA_SURF_OLD"); cur = v && v[0] == '1'; }
        int si = (cur && model->surf_fill_cursor >= 0 &&
                  model->surf_fill_cursor < model->surface_count)
                 ? model->surf_fill_cursor : model->surface_count - 1;
        if (si >= 0 && si < AOB_MAX_SURFACES) {
            model->surf_texa[si] = ai;
            const char *t = aob_texa_current(anim, 0);
            /* Same layer split as TEXT: after ENVM/ENVS this names the
             * reflection map, not the skin. */
            char *dst = model->surf_env_mode[si] ? model->surf_env_texture[si]
                                                 : model->surf_texture[si];
            if (t && dst[0] == '\0') {
                strncpy(dst, t, 63);
                dst[63] = '\0';
            }
        }
    }
    return next;
}

static int      g_argb_total, g_slen_total;
/* (398) Dateireihenfolge der ARGB-Eintraege -> Platz in vert_argb[]. Der
 * ROM kopiert eine COLA-Zeile in genau dieses Feld, also muss der Port
 * wissen, wohin. Wird je Objekt zurueckgesetzt. */
#define ASW_MAX_COLA_DST 8192
static int      g_argb_dst[ASW_MAX_COLA_DST];
static int      g_argb_dst_count;
/* (397) Bilanz statt Augenmass: wie oft gilt A == ARGB-Gesamtzahl, und wie
 * oft traegt dasselbe Objekt zugleich LMAP? */
static int      g_cola_objs, g_cola_match, g_cola_with_lmap, g_lmap_objs;
/* (406) Wie oft wurde ein externes Prop gesucht, und wie oft vergeblich? */
static int      g_prop_tries, g_prop_missing;
static int      g_corner_argb_objs, g_corner_argb_rejected;   /* (1169) */
static int      g_no_uv_objs;
static int      g_inma_inline, g_inma_empty, g_inma_seen, g_inma_nogate;
static int      g_inma_noname, g_inma_nomatr;
static int      g_inob_seen, g_inob_nogate;
static int      g_sunl_pending;
/* (427) Wieviele SUNL-Lichter hat der Lader absichtlich nicht ins Register
 * gelegt? Ohne diese Zahl meldet die Offsetprobe genau diese gewollte
 * Aenderung als Fehler. */
static int      g_sunl_skipped;
static int      g_cola_kept, g_cola_mismatch;

/* (1193) FILT carries a nested mode FourCC, BILI or NONE (FUN_8c0b8e80
 * strcmp's exactly those two) -- the per-surface texture filter, the same
 * field the AOB reader fills (aob_loader.c). This reader consumed the tag but
 * never recorded it, so every ASW surface -- the level's floors, walls,
 * carpets -- kept surf_filter = 0 and was sampled NEAREST (Villa: the carpet
 * blocky against the original's smooth one). After ENVM/ENVS the flag belongs
 * to the environment layer, as in aob_loader.c. HH_ASW_FILT_OLD=1 = old. */
static void asw_record_filt(AOBModel *model, const uint8_t *data, int offset, int end)
{
    static int old = -1;
    if (old < 0) { const char *e = getenv("HH_ASW_FILT_OLD"); old = (e && e[0] == '1'); }
    if (old || offset + 4 > end) return;
    int si = model->surface_count - 1;
    if (si < 0 || si >= AOB_MAX_SURFACES) return;
    uint32_t mode; memcpy(&mode, data + offset, 4);
    int bil = (mode == TAG_BILI) ? 1 : 0;
    if (model->surf_env_mode[si]) model->surf_env_filter[si] = (uint8_t)bil;
    else                          model->surf_filter[si]     = (uint8_t)bil;
}

static int parse_ind4_subtags(const uint8_t *data, int offset, int end, AOBModel *model)
{
    while (offset + 4 <= end) {
        uint32_t tag;
        memcpy(&tag, data + offset, 4);
        offset += 4;

        switch (tag) {
        case TAG_SURS: case TAG_SURE:
        case TAG_BILI:
            continue;
        case TAG_FILT:
            asw_record_filt(model, data, offset, end);
            continue;

        case TAG_ENVM:
        case TAG_ENVS: {
            /* One payload byte: reflection strength. Opens the surface's
             * second texture layer. */
            uint8_t strength = 0;
            if (!buf_read(&strength, 1, 1, data, &offset, end)) goto done;
            int si = model->surface_count - 1;
            if (si >= 0 && si < AOB_MAX_SURFACES) {
                model->surf_env_mode[si] = (tag == TAG_ENVS) ? 2 : 1;
                model->surf_env_strength[si] = strength;
            }
            model->env_mode = (tag == TAG_ENVS) ? 2 : 1;
            if (strength > model->env_strength_max)
                model->env_strength_max = strength;
            continue;
        }

        case TAG_TEXT: {
            uint16_t len = 0;
            if (!buf_read(&len, 2, 1, data, &offset, end)) goto done;
            int si = model->surface_count - 1;
            if (si >= 0 && si < AOB_MAX_SURFACES) {
                int copy = len;
                if (copy > 63) copy = 63;
                if (offset + copy <= end) {
                    /* After ENVM/ENVS this is the reflection layer, not the
                     * skin -- see surf_env_mode[] in aob_loader.h. */
                    char *dst = model->surf_env_mode[si]
                              ? model->surf_env_texture[si]
                              : model->surf_texture[si];
                    memcpy(dst, data + offset, copy);
                    dst[copy] = '\0';
                }
            }
            offset += len;
            continue;
        }

        case TAG_SLEN: {
            // u16 count + count×u8 stride hints
            if (offset + 2 > end) goto done;
            uint16_t slen_cnt;
            memcpy(&slen_cnt, data + offset, 2);
            offset += 2 + (int)slen_cnt;
            continue;
        }

        case TAG_SIND: {
            uint16_t cnt = 0;
            if (!buf_read(&cnt, 2, 1, data, &offset, end)) goto done;
            int max = (end - offset) / 2;
            if (cnt > max) cnt = max;
            if (cnt > AOB_MAX_INDICES - model->index_count)
                cnt = AOB_MAX_INDICES - model->index_count;
            for (int i = 0; i < cnt && offset + 2 <= end; i++) {
                uint16_t idx;
                memcpy(&idx, data + offset, 2);
                offset += 2;
                model->indices[model->index_count++] = idx;
            }
            if (model->surface_count > 0)
                model->surf_idx_count[model->surface_count - 1] = cnt;
            continue;
        }

        case TAG_UVVE: {
            uint16_t cnt = 0;
            if (!buf_read(&cnt, 2, 1, data, &offset, end)) goto done;
            if (cnt > AOB_MAX_UVS) cnt = AOB_MAX_UVS;
            { int si = model->surface_count - 1;
              if (si >= 0 && si < AOB_MAX_SURFACES)
                  model->surf_uv_start[si] = model->uv_count; }
            model->last_uvve_start = model->uv_count;   /* (867) for UVAN */
            for (int i = 0; i < cnt && offset + 8 <= end; i++) {
                float u = read_float(data, &offset, end);
                float v = read_float(data, &offset, end);
                if (model->uv_count < AOB_MAX_UVS) {
                    model->uvs[model->uv_count].u = u;
                    model->uvs[model->uv_count].v = v;
                    model->uv_count++;
                }
            }
            continue;
        }

        case TAG_ARGB: {
            uint16_t cnt = 0;
            buf_read(&cnt, 2, 1, data, &offset, end);
            g_argb_total += (int)cnt;
            { int si = model->surface_count - 1;
              if (cnt > 0 && si >= 0 && si < AOB_MAX_SURFACES) {
                  int vbase = model->surf_vert_start[si];
                  for (int i = 0; i < cnt && offset + 4 <= end; i++) {
                      uint32_t col; memcpy(&col, data + offset, 4); offset += 4;
                      if (i == 0) model->surf_argb[si] = col;
                      if (model->argb_count < AOB_MAX_ARGB)        /* (1169) the ROM's table */
                          model->argb_table[model->argb_count++] = col;
                      int vi = vbase + i;
                      if (vi >= 0 && vi < AOB_MAX_VERTICES)
                          model->vert_argb[vi] = col;
                      if (g_argb_dst_count < ASW_MAX_COLA_DST)
                          g_argb_dst[g_argb_dst_count++] =
                              (vi >= 0 && vi < AOB_MAX_VERTICES) ? vi : -1;
                  }
              } else {
                  for (int i = 0; i < cnt && g_argb_dst_count < ASW_MAX_COLA_DST; i++)
                      g_argb_dst[g_argb_dst_count++] = -1;
                  offset += cnt * 4;
              } }
            continue;
        }

        case TAG_POIN: {
            if (offset + 2 > end) continue;
            uint8_t vc_byte = data[offset];
            uint8_t cc_byte = data[offset + 1];
            offset += 2;

            uint16_t vert_count = 0, comp = 3;
            int data_off;
            if (cc_byte == 0 && vc_byte > 0 && vc_byte <= 128) {
                vert_count = vc_byte;
                data_off = offset;
            } else {
                uint16_t mode = 0;
                buf_read(&mode, 2, 1, data, &offset, end);
                if (mode == 4) { offset++; mode = 3; }
                int rf = (mode < 4) ? mode : 3;
                for (int i = 0; i < rf && offset < end; i++) offset++;
                if (offset + 4 <= end) {
                    memcpy(&vert_count, data + offset, 2); offset += 2;
                    memcpy(&comp, data + offset, 2); offset += 2;
                }
                if (comp == 0 || comp > 4) comp = 4;
                data_off = offset;
            }

            int stride = comp * 4;
            int data_end = data_off + vert_count * stride;
            if (data_end > end) data_end = end;
            if (vert_count > AOB_MAX_VERTICES - model->vertex_count)
                vert_count = AOB_MAX_VERTICES - model->vertex_count;

            offset = data_off;
            for (int i = 0; i < vert_count; i++) {
                if (offset + stride > end) break;
                float vals[4] = {0,0,0,0};
                for (int c = 0; c < (int)comp && c < 4 && offset + 4 <= end; c++) {
                    memcpy(&vals[c], data + offset, 4);
                    offset += 4;
                }
                model->vertices[model->vertex_count].x = vals[0];
                model->vertices[model->vertex_count].y = vals[1];
                model->vertices[model->vertex_count].z = vals[2];
                model->vertex_count++;
            }
            int consumed = vert_count * stride;
            offset = data_off + consumed;
            continue;
        }

        case TAG_TEXA: {
            /* Exact TEXA read -- see aob_parse_texa() in aob_loader.c. */
            int next = asw_take_texa(data, offset, end, model);
            if (next < 0) goto done;
            offset = next;
            continue;
        }

        case TAG_IND4: {
            // Nested IND\x04 — skip u16 count, find first sub-tag, parse
            offset += 2;
            int sub_start = find_mesh_subtag(data, offset, end);
            if (sub_start < 0) goto done;
            offset = parse_ind4_subtags(data, sub_start, end, model);
            continue;
        }

        case TAG_3DTM:
            offset += 48;
            continue;

        case TAG_EEOF:
            goto done;

        default:
            // Unknown tag — stop to avoid scanning past object boundaries
            goto done;
        }
    }
done:
    return offset;
}

/* (397) Probe: stimmt die COLA-Zahl mit der Vertexzahl desselben Objekts
 * ueberein? Nur Diagnose, per HH_ASW_COLA_DUMP=1. */
static int      g_cola_n = -1, g_cola_a = -1;
static uint32_t g_cola_first[6];
static uint16_t g_cola_hdr[8];
static int      g_lmap_entries, g_lmap_verts, g_lmap_idx;

/* LMAP -- Lightmap-Block, ROM-belegt an `FUN_8c0b9790` (todo (395)).
 *
 * Bis hierher stand im Port `offset += 2 + cnt*8`. Das war geraten (todo.md
 * Zeile 186, "correct format is u16 count + count x 8 bytes") und ist falsch:
 * der DC liest je Eintrag eine VARIABEL lange Folge. Aus der Lesereihenfolge
 * von `FUN_8c0b9790` (jedes `fread` mit Groesse/Anzahl abgelesen):
 *
 *   u16 N
 *   je Eintrag:
 *     f32[4]                          Ebenengleichung o.ae.   (16 B)
 *     f32[3]                          Vec3 A                  (12 B)
 *     f32[3]                          Vec3 B                  (12 B)
 *     u16 strip_count                                          (2 B)
 *     u8  strip_len[strip_count]      wie SLEN
 *     u16[3] vert[sum(strip_len)]     (Vertex, UV, ?) wie SIND (6 B je Vertex)
 *     u16 index_count                                          (2 B)
 *     u16 index[index_count]
 *
 * Byte-exakt nachgerechnet an den ersten zwei Eintraegen von
 * `E2_GASSTATION.ASW` (0x6c0 und 0x70f): beide Vec3 sind Einheitsachsen, die
 * Vertextripel sind (5,0,0)/(7,1,0)/(4,2,0)/(6,3,0), und Eintrag 2 beginnt
 * genau dort, wo diese Rechnung ihn erwartet.
 *
 * Gibt den Offset hinter dem Block zurueck, oder -1 wenn er nicht passt.
 * `offset` zeigt hinter die LMAP-Marke. */
static int asw_skip_lmap(const uint8_t *data, int offset, int end)
{
    if (offset + 2 > end) return -1;
    uint16_t n;
    memcpy(&n, data + offset, 2);
    offset += 2;
    g_lmap_entries += (int)n;
    for (int i = 0; i < (int)n; i++) {
        offset += 16 + 12 + 12;                 /* f32[4] + Vec3 + Vec3 */
        if (offset + 2 > end) return -1;
        uint16_t strips;
        memcpy(&strips, data + offset, 2);
        offset += 2;
        if (offset + (int)strips > end) return -1;
        int verts = 0;
        for (int k = 0; k < (int)strips; k++) verts += data[offset + k];
        offset += (int)strips;
        offset += verts * 6;
        g_lmap_verts += verts;
        if (offset + 2 > end) return -1;
        uint16_t idx;
        memcpy(&idx, data + offset, 2);
        g_lmap_idx += (int)idx;
        offset += 2 + (int)idx * 2;
        if (offset > end) return -1;
    }
    return offset;
}


/* (1144) for glow_draw.c: this object's POIN as it stands in the file (the
 * DC's world coordinates) and where its LMAP block(s) lie */
static float   g_raw_poin[AOB_MAX_VERTICES * 3];
static int     g_raw_n;
static const uint8_t *g_lmap_at[8];
static int     g_lmap_len[8], g_lmap_n;

static int parse_inline_mesh(const uint8_t *data, int offset, int end,
                              AOBModel *model, float pos_out[3], int *is_billboard_out,
                              int *alpha_out)
{
    memset(model, 0, sizeof(*model));
    g_raw_n = 0; g_lmap_n = 0;
    model->cola_group = -1;
    model->cola_level = -1;
    g_argb_dst_count  = 0;
    /* Dieselben Vorgaben wie `aob_load_data()` in aob_loader.c setzt. Hier
     * stand nur `surf_argb`, und das hatte Folgen:
     *
     *   - `surf_visible` blieb 0, und `aob_render_with_matrix()` ueberspringt
     *     jede Flaeche mit `if (!model->surf_visible[si]) continue;`. Die
     *     Inline-Geometrie eines Levels wurde also **nie gezeichnet**.
     *     Gemessen mit `tools/scene_preview.c`: 161 Flaechen, 0 sichtbar,
     *     null abgeschickte Vertices (todo (359)).
     *   - `surf_texa` blieb 0, und 0 ist ein GUELTIGER Index in die
     *     TEXA-Texturanimationen -- jede Flaeche haette an Animation 0
     *     gehangen. Der Kommentar in aob_loader.c warnt woertlich davor.
     *   - `surf_obj_node` blieb 0 statt -1, also "gehoert zu Knoten 0"
     *     statt "gehoert zu keinem".
     *
     * `surf_fill_cursor` und `slot_to_node` bleiben absichtlich beim
     * memset-Wert: die steuern das Einlesen selbst, und dieser Parser ist
     * anders gebaut als der AOB-Parser. Was hier steht, sind Vorgaben fuer
     * das ZEICHNEN, nicht fuers Parsen. */
    for (int i = 0; i < AOB_MAX_SURFACES; i++) {
        model->surf_argb[i]     = 0xFFFFFFFF;
        model->surf_visible[i]  = 1;
        model->surf_obj_node[i] = -1;
        model->surf_texa[i]     = -1;
    }
    pos_out[0] = pos_out[1] = pos_out[2] = 0;
    if (is_billboard_out) *is_billboard_out = 0;
    if (alpha_out) *alpha_out = 255;   /* undurchsichtig, bis ALPA etwas anderes sagt */
    model->model_alpha = 255;
    int has_matr = 0;
    float matr[12] = {1,0,0,0, 0,1,0,0, 0,0,1,0}; /* 3×4 row-major, translation at [3][7][11] */
    float sub_used[3] = { 0, 0, 0 };   /* (1169) what the POIN subtraction took off */
    int   sub_from = -1, sub_to = -1;

    // Scan forward to first known mesh tag, skipping count bytes /
    // alignment padding / unknown leading metadata.
    int scan = offset;
    while (scan + 4 <= end) {
        uint32_t p;
        memcpy(&p, data + scan, 4);
        if (is_mesh_subtag(p)) break;
        scan++;
    }
    if (scan + 4 <= end) offset = scan;

    while (offset + 4 <= end) {
        uint32_t tag;
        if (offset + 4 > end) break;
        memcpy(&tag, data + offset, 4);
        offset += 4;

        switch (tag) {
        case TAG_3DTM:
            offset += 48;
            break;

        case TAG_RADI: {
            if (offset + 4 <= end) {
                float r;
                memcpy(&r, data + offset, 4);
                model->radius = r;
                offset += 4;
            }
            break;
        }

        case TAG_BBOX:
            offset += 24;
            break;

        case TAG_ALPA:
            /* Ein Byte Deckkraft. Bis (370) wurde es hier nur uebersprungen,
             * obwohl der DC-Leser es aufhebt (`FUN_8c0bade4` Fall 9). Es wird
             * jetzt herausgereicht -- vorerst nur, um es zu ZAEHLEN. */
            if (offset < end) {
                if (alpha_out) *alpha_out = data[offset];
                model->model_alpha = data[offset];
            }
            offset += 1;
            break;

        case TAG_POS_:
            if (offset + 12 <= end) {
                memcpy(&pos_out[0], data + offset, 4);
                memcpy(&pos_out[1], data + offset + 4, 4);
                memcpy(&pos_out[2], data + offset + 8, 4);
                offset += 12;
            }
            break;

        case TAG_LMAP: {
            /* HH_ASW_LMAP=0 stellt die alte, geratene Laenge wieder her --
             * die Kontrollseite der Messung in (395). */
            static int use_rom = -1;
            if (use_rom < 0) {
                const char *e = getenv("HH_ASW_LMAP");
                use_rom = (e && e[0] == '0') ? 0 : 1;
            }
            if (use_rom) {
                int next = asw_skip_lmap(data, offset, end);
                if (next < 0) goto done;
                if (g_lmap_n < 8) { g_lmap_at[g_lmap_n] = data + offset; g_lmap_len[g_lmap_n++] = next - offset; }
                offset = next;
            } else {
                uint16_t cnt = 0;
                if (offset + 2 <= end) {
                    memcpy(&cnt, data + offset, 2);
                    offset += 2 + (int)cnt * 8;
                    if (offset > end) offset = end;
                }
            }
            break;
        }

        case TAG_SURF: {
            // cnt surfaces follow as SURS/SLEN/SIND/SURE sub-blocks;
            // each SURS opens one surface slot in the outer loop below
            uint16_t cnt = 0;
            buf_read(&cnt, 2, 1, data, &offset, end);
            (void)cnt;
            break;
        }

        case TAG_SLEN: {
            if (offset + 2 > end) break;
            uint16_t slen_cnt;
            memcpy(&slen_cnt, data + offset, 2);
            offset += 2;
            int si = model->surface_count - 1;
            if (si >= 0 && si < AOB_MAX_SURFACES) {
                g_slen_total += (int)slen_cnt;
                int n = slen_cnt < AOB_MAX_STRIPS ? slen_cnt : AOB_MAX_STRIPS;
                model->surf_strip_count[si] = n;
                for (int k = 0; k < n && offset < end; k++)
                    model->surf_strip_lens[si][k] = data[offset++];
                offset += slen_cnt - n;
            } else {
                offset += slen_cnt;
            }
            break;
        }

        case TAG_SIND: {
            uint16_t cnt = 0;
            if (!buf_read(&cnt, 2, 1, data, &offset, end)) break;
            // Each entry is 6 bytes: (u16 poin_vertex_idx, u16 uv_idx, u16 pad)
            /* (395) Die Kappungen durften den OFFSET nicht mehr veraendern.
             * Vorher wurde `cnt` selbst gekappt und die Schleife lief nur so
             * weit -- ein volles Indexfeld liess den Leser also mitten im
             * Strom stehen. Gemessen an E2_HQ_3.ASW: SIND bei 0x89b7a
             * deklariert 298 Eintraege, der Port verbrauchte 109
             * (= 16384 - index_count) und lief danach 13 KB blind weiter.
             * Jetzt wird nur noch das SPEICHERN gekappt. */
            int payload = (int)cnt * 6;
            int store = (int)cnt;
            int avail = (end - offset) / 6;
            if (store > avail) store = avail;
            if (store > AOB_MAX_INDICES - model->index_count)
                store = AOB_MAX_INDICES - model->index_count;
            if (store < 0) store = 0;
            for (int i = 0; i < store; i++) {
                uint16_t vi, uv_idx, argb_idx;
                memcpy(&vi, data + offset + i * 6,     2);
                memcpy(&uv_idx, data + offset + i * 6 + 2, 2);
                memcpy(&argb_idx, data + offset + i * 6 + 4, 2);   /* (1169) FUN_8c0b935c: the corner's ARGB index */
                model->uv_indices[model->index_count] = uv_idx;
                model->argb_indices[model->index_count] = argb_idx;
                model->indices[model->index_count++] = vi;
            }
            offset += payload;
            if (offset > end) offset = end;
            model->has_explicit_uvs = 1;
            model->has_explicit_argb = 2;   /* (1169) provisional, validated at the object's end */
            if (model->surface_count > 0)
                model->surf_idx_count[model->surface_count - 1] = store;
            break;
        }

        case TAG_ENVM:
        case TAG_ENVS: {
            /* One payload byte: reflection strength. Opens the surface's
             * second texture layer. */
            uint8_t strength = 0;
            if (!buf_read(&strength, 1, 1, data, &offset, end)) break;
            int si = model->surface_count - 1;
            if (si >= 0 && si < AOB_MAX_SURFACES) {
                model->surf_env_mode[si] = (tag == TAG_ENVS) ? 2 : 1;
                model->surf_env_strength[si] = strength;
            }
            model->env_mode = (tag == TAG_ENVS) ? 2 : 1;
            if (strength > model->env_strength_max)
                model->env_strength_max = strength;
            break;
        }

        case TAG_TEXT: {
            uint16_t len = 0;
            if (!buf_read(&len, 2, 1, data, &offset, end)) break;
            int si = model->surface_count - 1;
            if (si >= 0 && si < AOB_MAX_SURFACES) {
                int copy = len;
                if (copy > 63) copy = 63;
                if (offset + copy <= end) {
                    /* After ENVM/ENVS this is the reflection layer, not the
                     * skin -- see surf_env_mode[] in aob_loader.h. */
                    char *dst = model->surf_env_mode[si]
                              ? model->surf_env_texture[si]
                              : model->surf_texture[si];
                    memcpy(dst, data + offset, copy);
                    dst[copy] = '\0';
                }
            }
            offset += len;
            break;
        }

        case TAG_UVVE: {
            uint16_t cnt = 0;
            if (!buf_read(&cnt, 2, 1, data, &offset, end)) break;
            /* (395) wie bei SIND: die Kappung begrenzt nur das Speichern. */
            int uv_start = offset, uv_payload = (int)cnt * 8;
            if (cnt > AOB_MAX_UVS) cnt = AOB_MAX_UVS;
            { int si = model->surface_count - 1;
              if (si >= 0 && si < AOB_MAX_SURFACES)
                  model->surf_uv_start[si] = model->uv_count; }
            model->last_uvve_start = model->uv_count;   /* (867) for UVAN */
            for (int i = 0; i < cnt && offset + 8 <= end; i++) {
                float u, v;
                memcpy(&u, data + offset, 4); offset += 4;
                memcpy(&v, data + offset, 4); offset += 4;
                if (model->uv_count < AOB_MAX_UVS) {
                    model->uvs[model->uv_count].u = u;
                    model->uvs[model->uv_count].v = v;
                    model->uv_count++;
                }
            }
            offset = uv_start + uv_payload;
            if (offset > end) offset = end;
            break;
        }

        case TAG_ARGB: {
            uint16_t cnt = 0;
            buf_read(&cnt, 2, 1, data, &offset, end);
            g_argb_total += (int)cnt;
            { int si = model->surface_count - 1;
              if (cnt > 0 && si >= 0 && si < AOB_MAX_SURFACES) {
                  int vbase = model->surf_vert_start[si];
                  for (int i = 0; i < cnt && offset + 4 <= end; i++) {
                      uint32_t col; memcpy(&col, data + offset, 4); offset += 4;
                      if (i == 0) model->surf_argb[si] = col;
                      if (model->argb_count < AOB_MAX_ARGB)        /* (1169) the ROM's table */
                          model->argb_table[model->argb_count++] = col;
                      int vi = vbase + i;
                      if (vi >= 0 && vi < AOB_MAX_VERTICES)
                          model->vert_argb[vi] = col;
                      if (g_argb_dst_count < ASW_MAX_COLA_DST)
                          g_argb_dst[g_argb_dst_count++] =
                              (vi >= 0 && vi < AOB_MAX_VERTICES) ? vi : -1;
                  }
              } else {
                  for (int i = 0; i < cnt && g_argb_dst_count < ASW_MAX_COLA_DST; i++)
                      g_argb_dst[g_argb_dst_count++] = -1;
                  offset += cnt * 4;
              } }
            break;
        }

        case TAG_POIN: {
            // ASW inline POIN: u16 count (LE) + count × 12 bytes (3 × f32 XYZ)
            // Without MATR: vertices are in world space — subtract translation to get local.
            // With MATR: vertices are in local space — apply 3×3 rotation (no translation).
            if (offset + 2 > end) break;
            uint16_t vert_count;
            memcpy(&vert_count, data + offset, 2);
            offset += 2;
            /* (395) wie bei SIND: die Kappung darf nur das Speichern
             * begrenzen, nicht den Offset. */
            int poin_start   = offset;
            int poin_payload = (int)vert_count * 12;
            if (vert_count > AOB_MAX_VERTICES - model->vertex_count)
                vert_count = (uint16_t)(AOB_MAX_VERTICES - model->vertex_count);
            for (int i = 0; i < vert_count && offset + 12 <= end; i++) {
                float x, y, z;
                memcpy(&x, data + offset,     4);
                memcpy(&y, data + offset + 4, 4);
                memcpy(&z, data + offset + 8, 4);
                offset += 12;
                if (g_raw_n < AOB_MAX_VERTICES) {
                    g_raw_poin[3 * g_raw_n] = x; g_raw_poin[3 * g_raw_n + 1] = y; g_raw_poin[3 * g_raw_n + 2] = z;
                    g_raw_n++;
                }
                /* `HH_ASW_NOMATR=1`: die MATR-Drehung NICHT anwenden. Grund
                 * zum Messen: der DC-Zeichenpfad (FUN_8c0c3b34 -> FUN_8c0cb494
                 * -> FUN_8c0c3fa4) enthaelt **null** `ftrv` und **null**
                 * `frchg`, waehrend die SDK-Schicht 33 bzw. 34 hat -- er wendet
                 * also keine Objektmatrix an (todo (364)). Wenn das stimmt,
                 * sind die Dateivertices bereits endgueltig und diese Drehung
                 * ist eine Zutat des Ports. */
                static int nomatr = -1;
                if (nomatr < 0) {
                    const char *e = getenv("HH_ASW_NOMATR");
                    nomatr = (e && e[0] == '1') ? 1 : 0;
                }
                if (has_matr && !nomatr) {
                    model->vertices[model->vertex_count].x = matr[0]*x + matr[1]*y + matr[2]*z;
                    model->vertices[model->vertex_count].y = matr[4]*x + matr[5]*y + matr[6]*z;
                    model->vertices[model->vertex_count].z = matr[8]*x + matr[9]*y + matr[10]*z;
                } else if (has_matr) {
                    model->vertices[model->vertex_count].x = x;
                    model->vertices[model->vertex_count].y = y;
                    model->vertices[model->vertex_count].z = z;
                } else {
                    /* Hier stand `x - pos_out[0]` usw. -- die Position wurde
                     * von jedem Vertex ABGEZOGEN, und `obj_set_pos()` addierte
                     * sie spaeter wieder. Fuer modell-lokale Vertices heisst
                     * das netto: das Objekt landet am WELTURSPRUNG statt an
                     * seiner Position.
                     *
                     * Belegt in zwei Richtungen (todo (362)):
                     *   ROM: `FUN_8c0bade4`s Fall 0xc (`POS_`) ist ein blankes
                     *        `fread(rec+0x0c, 4, 3, f)` -- die Vertices werden
                     *        nicht angefasst. Fall 0xb (`MATR`) legt die Matrix
                     *        nach `+0x08` und zieht ihre Translation ueber
                     *        `FUN_8c09aeb2` nach demselben `+0x0c`. `MATR` und
                     *        `POS_` sind ALTERNATIVE Quellen fuer dieselbe
                     *        Position, keine zwei zu verkettenden Schritte.
                     *   Messung: bei 'A03_Signs34' ist der Vertex-Schwerpunkt
                     *        (+51303, -175, -2849) und die Position
                     *        (-51303, +175, +2849) -- die exakte Negation in
                     *        allen drei Komponenten, also lagen die Rohvertices
                     *        bei 0 und waren modell-lokal.
                     *
                     * `HH_ASW_SUBPOS=1` stellt das alte Verhalten zurueck. */
                    /* VORGABE BLEIBT DER ABZUG. Ihn wegzulassen ist NICHT
                     * die Loesung -- gemessen an FACTORYAREA:
                     *     Level (Kollision)  x +-74662  y -4138..4090
                     *     mit Abzug          x -64332..56496   y -12358..45597
                     *     ohne Abzug         x -122353..103450 y  -6814..5567
                     * Der Abzug repariert Y und verdoppelt X/Z. Die Regel ist
                     * also PRO OBJEKT verschieden, und welche Objekte
                     * weltraeumliche Vertices haben, ist nicht ausgelesen.
                     * `HH_ASW_SUBPOS=0` schaltet ihn zum Messen ab. */
                    static int subpos = -1;
                    if (subpos < 0) {
                        const char *e = getenv("HH_ASW_SUBPOS");
                        subpos = (e && e[0] == '0') ? 0 : 1;
                    }
                    model->vertices[model->vertex_count].x = subpos ? x - pos_out[0] : x;
                    model->vertices[model->vertex_count].y = subpos ? y - pos_out[1] : y;
                    model->vertices[model->vertex_count].z = subpos ? z - pos_out[2] : z;
                    if (subpos) {
                        if (sub_from < 0) sub_from = model->vertex_count;
                        sub_to = model->vertex_count + 1;
                        sub_used[0] = pos_out[0]; sub_used[1] = pos_out[1]; sub_used[2] = pos_out[2];
                    }
                }
                model->vertex_count++;
            }
            offset = poin_start + poin_payload;
            if (offset > end) offset = end;
            break;
        }

        case TAG_IND4: {
            offset += 2;
            int sub_start = find_mesh_subtag(data, offset, end);
            if (sub_start < 0) break;
            offset = parse_ind4_subtags(data, sub_start, end, model);
            break;
        }

        case TAG_SURS: {
            // Start of a surface sub-block — open a new surface slot
            if (model->surface_count < AOB_MAX_SURFACES) {
                model->surf_vert_start[model->surface_count] = model->vertex_count;
                model->surf_idx_start[model->surface_count] = model->index_count;
                model->surf_bone[model->surface_count] = -1;
                model->surface_count++;
            }
            break;
        }
        case TAG_SURE:
            break;

        /* (402) `FILT` traegt eine geschachtelte FourCC, keine leere
         * Nutzlast. docs/formats.md sagt das seit dem 2026-08-08 ("one
         * nested FourCC (4 bytes), matched against a 2-entry table"), der
         * Port las sie bisher als eigenstaendiges Tag. Das ging gut, solange
         * die geschachtelte Marke `BILI` war -- die hatte zufaellig einen
         * eigenen, leeren Fall. Im Korpus stehen aber **12 mal `NONE`**
         * (gegen 51 929 `BILI`), und dort brach der Inline-Leser ab.
         * Jetzt wird die geschachtelte Marke verbraucht, egal welche. */
        case TAG_FILT:
            asw_record_filt(model, data, offset, end);
            offset += 4;
            break;
        case TAG_BILI:
            break;

        /* `VISA` -- Eintrag 26 der 27er-Tabelle, `u16 len` + `len` Byte.
         * Im ganzen Korpus zweimal, beide Male mit Laenge 0; ohne Fall
         * brach der Leser trotzdem ab. */
        case TAG_VISA: {
            if (offset + 2 > end) goto done;
            uint16_t vlen;
            memcpy(&vlen, data + offset, 2);
            offset += 2 + (int)vlen;
            if (offset > end) offset = end;
            break;
        }

        /* (395) Die drei fehlten und rissen den Lauf ab. Sie stehen seit
         * langem in docs/formats.md ("SURS -- eigene 15er-Tabelle bei
         * 0x8c13d674", FUN_8c0b8f2e) -- nur nicht hier: `ADDI` liess
         * parse_inline_mesh in `default: goto done` laufen, und der Hauptlauf
         * lief danach in 4-Byte-Schritten ueber den Rest des Objekts. */
        /* (1220) Und wirkungslos waren sie danach immer noch: beide setzen auf
         * der DC ein Bit im Flaechenwort der zuletzt angelegten Flaeche
         * (FUN_8c0b935c: ADDI `or #16`, NFOG `or #64`), genau wie FILT oben.
         * ADDI = additiv + durchscheinend, NFOG = TSP "kein Nebel"
         * (FUN_8c0c3fa4). 1651 ADDI / 1442 NFOG in den .ASW des Korpus.
         * HH_ASW_ADDI_OLD=1 / HH_NFOG=0 = Kontrollarme. */
        case TAG_ADDI: {
            static int addi_old = -1;
            if (addi_old < 0) { const char *e = getenv("HH_ASW_ADDI_OLD"); addi_old = (e && e[0] == '1'); }
            int si = model->surface_count - 1;
            if (!addi_old && si >= 0 && si < AOB_MAX_SURFACES) {
                if (model->surf_env_mode[si]) model->surf_env_additive[si] = 1;
                else                          model->surf_additive[si] = 1;
            }
            break;
        }
        case TAG_NFOG: {
            int si = model->surface_count - 1;
            if (si >= 0 && si < AOB_MAX_SURFACES) model->surf_nofog[si] = 1;
            break;
        }

        case TAG_UVAN: {
            /* HH_ASW_UVAN=0 stellt das alte Aussteigen her. */
            static int uvan_rom = -1;
            if (uvan_rom < 0) {
                const char *e = getenv("HH_ASW_UVAN");
                uvan_rom = (e && e[0] == '0') ? 0 : 1;
            }
            if (!uvan_rom) goto done;
            int next = aob_skip_uvan(data, offset, end);
            if (next < 0) goto done;
            aob_uvan_keep(model, data, offset, next, -1);   /* (867) */
            offset = next;
            break;
        }
        case TAG_MIMA:
            offset += 2;
            break;

        case TAG_OBJE:
            goto done;

        case TAG_EEOF:
        case TAG_EOF_:
            goto done;

        case TAG_OBJS:
            goto done;

        // Non-geometry metadata tags — skip past their payload to reach POIN/SURF
        case TAG_SUN_:
            offset += 24;
            break;
        case TAG_NOPO:
            offset += 4;
            break;
        case TAG_HOTS:
            offset += 4;
            break;
        case TAG_FALL:
            offset += 4;
            break;
        case TAG_INTE:
            offset += 4;
            break;
        case TAG_CONT:
            offset += 4;
            break;
        case TAG_FSUR:
            offset += 3;
            break;
        case TAG_LODM: {
            /* u16 count + count × f32 LOD distance thresholds */
            if (offset + 2 <= end) {
                uint16_t lod_count;
                memcpy(&lod_count, data + offset, 2);
                offset += 2 + (int)lod_count * 4;
                if (offset > end) offset = end;
            }
            break;
        }
        case TAG_COLA: {
            /* HH_ASW_COLA=0 stellt den alten 4-Byte-Sprung her. */
            static int cola_rom = -1;
            if (cola_rom < 0) {
                const char *e = getenv("HH_ASW_COLA");
                cola_rom = (e && e[0] == '0') ? 0 : 1;
            }
            if (cola_rom) {
                int next = aob_skip_cola(data, offset, end);
                if (next < 0) goto done;
                /* (398) Die Tafel selbst aufheben. Sie ist (n+1) x A gross
                 * und steht hinter 16 Byte Kopf und n*6 Byte Feldern. */
                if (offset + 16 <= end) {
                    uint16_t ca, cn, cid;
                    memcpy(&ca,  data + offset,      2);
                    memcpy(&cn,  data + offset + 2,  2);
                    memcpy(&cid, data + offset + 12, 2);   /* +0xec */
                    int rows = (int)cn + 1, wide = (int)ca;
                    int tail = offset + 16 + (int)cn * 6;
                    long long bytes = (long long)rows * wide * 4;
                    if (wide > 0 && rows > 0 && tail + bytes <= end) {
                        uint32_t *rp = (uint32_t *)malloc((size_t)bytes);
                        if (rp) {
                            memcpy(rp, data + tail, (size_t)bytes);
                            free(model->cola_rows);
                            model->cola_rows   = rp;
                            model->cola_states = rows;
                            model->cola_width  = wide;
                            model->cola_group  = (int)cid;
                            model->cola_level  = -1;
                            /* (1357) Zeitsteuerung; Zeilen = cola_rows */
                            model->cola_count = 0;
                            aob_cola_add(model, data, offset, end, -1, 0);
                        }
                    }
                }
                if (offset + 16 <= end) {
                    uint16_t ca, cn;
                    memcpy(&ca, data + offset,     2);
                    memcpy(&cn, data + offset + 2, 2);
                    g_cola_a = ca; g_cola_n = cn;
                    /* Kopf: 8 u16 in der Lesereihenfolge von FUN_8c0bade4
                     * Fall 0x18 -- A, n, +0xdc, +0xc8, +0xcc, +0xd0,
                     * +0xec (die Ausloeser-Id!), und der Rahmenwert. */
                    for (int q = 0; q < 8; q++)
                        memcpy(&g_cola_hdr[q], data + offset + q * 2, 2);
                    /* Anfang des u32-Nachspanns: 16 Byte Kopf + n*6 */
                    int tail = offset + 16 + (int)cn * 6;
                    for (int q = 0; q < 6; q++)
                        g_cola_first[q] = (tail + q * 4 + 4 <= end)
                                        ? *(const uint32_t *)(data + tail + q * 4) : 0;
                }
                offset = next;
            } else {
                offset += 4;
            }
            break;
        }
        case TAG_COLO:
        case TAG_VALP:
            /* zero-byte marker tags — no payload */
            break;
        case TAG_MATR:
            if (offset + 48 <= end) {
                memcpy(matr, data + offset, 48);
                pos_out[0] = matr[3];
                pos_out[1] = matr[7];
                pos_out[2] = matr[11];
                has_matr = 1;
                offset += 48;
            }
            break;
        case TAG_2DOB:
            /* Vier Byte Nutzlast: zwei u16. Der DC-Leser `FUN_8c0b880c` liest
             * das erste als Flagge und, wenn sie ungleich 0 ist, das zweite
             * und legt dessen niedriges Byte nach `satz+0x02` -- es gibt also
             * einen MODUS, nicht nur ein Ja/Nein.
             *
             * Der Kommentar hier sagte "always 01 00 01 00". Gemessen ueber
             * 6 `.ASW` (todo (373)): **1676x `01 00 01 00`, 5x `01 00 00 00`**
             * -- fast immer, nicht immer. Die fuenf Ausnahmen sind vier
             * `A05_Bush_fine*` in BEACHAREA und ein `SH121Plane01` in
             * E1_ANGELA_INDOOR.
             *
             * Der Modus wird weiterhin verworfen, und das ist begruendet: die
             * Laternenmasten (`A05_J_spot*`, 63 Stueck allein in FACTORYAREA)
             * tragen denselben Modus 1 wie alles andere. Er trennt also nicht,
             * was fuer das Billboardproblem aus (372) getrennt werden muesste.
             * Wer ihn spaeter braucht, findet hier die Zahlen. */
            offset += 4;
            if (is_billboard_out) *is_billboard_out = 1;
            break;
        case TAG_OMNI:
            /* OMNI payload: POSI(4) + float[5]: x, y, z, radius, attenuation */
            if (offset + 24 <= end) {
                uint32_t subtag;
                memcpy(&subtag, data + offset, 4);
                if (subtag == TAG_POSI) {
                    memcpy(&pos_out[0], data + offset + 4,  4);
                    memcpy(&pos_out[1], data + offset + 8,  4);
                    memcpy(&pos_out[2], data + offset + 12, 4);
                }
                offset += 24;
            }
            break;
        case TAG_2BOX:
            /* ends the inline-mesh block (preceding POIN vertices were bbox, not renderable) */
            goto done;

        case TAG_TEXA: {
            /* Exact TEXA read -- see aob_parse_texa() in aob_loader.c. */
            int next = asw_take_texa(data, offset, end, model);
            if (next < 0) goto done;
            offset = next;
            break;
        }

        default:
            goto done;
        }
    }

done:
    /* (1169) A billboard's file vertices are already LOCAL around its
     * position (Stern Mansion's chandelier flares: (11,18,0)-sized quads);
     * the subtraction above turned them into (-25455,-889,-56629) and the
     * billboard turn then drew the bulbs far outside the room. The DC turns
     * a billboard about its position, so the vertices must stay local.
     * HH_ASW_BILLBOARD_SUB=1 = the old way. */
    if (is_billboard_out && *is_billboard_out && !has_matr && sub_from >= 0) {
        static int old = -1;
        if (old < 0) { const char *e = getenv("HH_ASW_BILLBOARD_SUB"); old = (e && e[0] == '1'); }
        if (!old)
            for (int v = sub_from; v < sub_to && v < model->vertex_count; v++) {
                model->vertices[v].x += sub_used[0];
                model->vertices[v].y += sub_used[1];
                model->vertices[v].z += sub_used[2];
            }
    }
    /* (423) Der DC macht nach dem Laden einen Durchgang, der bei Objekten
     * OHNE UV-Daten jeden SIND-UV-Index auf 0 setzt und sie auf einen
     * gemeinsamen Ersatzeintrag zeigen laesst (FUN_8c0bc854, Schleife am
     * Ende). Objekte mit Modusbyte 2 (INOB) sind ausgenommen. Hier wird
     * vorerst nur gezaehlt, wie viele Objekte das betraefe. */
    if (model->index_count > 0 && model->uv_count == 0) {
        g_no_uv_objs++;
        /* Dasselbe tun wie der DC: jeden UV-Index auf 0 setzen. Ohne das
         * zeigen die aus SIND gelesenen Indizes in eine leere Tabelle.
         * Die INOB-Ausnahme des ROMs ergibt sich hier von selbst -- der
         * INOB-Zweig in `asw_load` ruft `parse_inline_mesh` gar nicht auf,
         * er hat seinen eigenen Unterschilder-Lauf. */
        static int fix = -1;
        if (fix < 0) {
            const char *e = getenv("HH_ASW_UVFIX");
            fix = (e && e[0] == '0') ? 0 : 1;
        }
        if (fix)
            for (int i = 0; i < model->index_count && i < AOB_MAX_INDICES; i++)
                model->uv_indices[i] = 0;
    }
    /* (398) Zielliste festschreiben. Sie entsteht erst mit den ARGB-Tags,
     * die im Strom hinter COLA stehen koennen -- deshalb hier und nicht im
     * COLA-Fall. Passt die Laenge nicht, wird die Bank verworfen statt
     * halb angewandt: eine falsch zugeordnete Farbe waere schlimmer als
     * gar keine. */
    /* (1169) The strip corners' colours by their own ARGB index, as the ROM
     * reads them (FUN_8c0b935c) -- not the ARGB entries laid onto the
     * vertices in file order, which put Stern Mansion's baked wall light on
     * the wrong corners (hard yellow columns instead of the soft gradient of
     * the original). Valid only if every index lands in the table; else the
     * old per-vertex colours stay. HH_ASW_CORNER_ARGB=0 = the old way. */
    {
        static int on = -1;
        if (on < 0) { const char *e = getenv("HH_ASW_CORNER_ARGB"); on = !(e && e[0] == '0'); }
        if (model->has_explicit_argb == 2) {
            int ok = on && model->argb_count > 0;
            for (int i = 0; ok && i < model->index_count; i++)
                if (model->argb_indices[i] >= model->argb_count) ok = 0;
            model->has_explicit_argb = ok ? 1 : 0;
            if (ok) g_corner_argb_objs++; else if (model->argb_count > 0) g_corner_argb_rejected++;
        }
    }
    if (g_argb_dst_count > 0) {
        int *sl = (int *)malloc(sizeof(int) * (size_t)g_argb_dst_count);
        if (sl) {
            memcpy(sl, g_argb_dst, sizeof(int) * (size_t)g_argb_dst_count);
            model->argb_slots      = sl;
            model->argb_slot_count = g_argb_dst_count;
        }
    }
    if (model->cola_rows) {
        /* Die Zeile passt nur, wenn sie genauso lang ist wie das Farbfeld
         * des Objekts -- der ROM setzt das voraus (FUN_8c1147f0 laeuft ueber
         * `A` und schreibt in ein Feld der Laenge `obj+0x20`). Passt es
         * nicht, wird die Bank verworfen statt halb angewandt. */
        if (model->argb_slot_count != model->cola_width || model->cola_width <= 0) {
            free(model->cola_rows);
            model->cola_rows = NULL;
            model->cola_states = model->cola_width = 0;
            model->cola_group = -1;
            g_cola_mismatch++;
        } else {
            g_cola_kept++;
        }
    }
    {
        static int dump = -1;
        if (dump < 0) {
            const char *e = getenv("HH_ASW_COLA_DUMP");
            dump = (e && e[0] == '1') ? 1 : 0;
        }
        if (dump && (g_cola_n >= 0 || g_lmap_entries > 0)) {
            if (g_cola_n >= 0)
            fprintf(stderr, "[cola] Kopf %u %u %u %u %u %u  Id=%u  Rahmen=%u | n=%d A=%d -> (n+1)*A=%d  Vert=%d Idx=%d UV=%d Flaechen=%d  "
                            "Nachspann: %08x %08x %08x\n",
                    g_cola_hdr[0], g_cola_hdr[1], g_cola_hdr[2], g_cola_hdr[3],
                    g_cola_hdr[4], g_cola_hdr[5], g_cola_hdr[6], g_cola_hdr[7],
                    g_cola_n, g_cola_a, (g_cola_n + 1) * g_cola_a,
                    model->vertex_count, model->index_count, model->uv_count,
                    model->surface_count,
                    g_cola_first[0], g_cola_first[1], g_cola_first[2]);
            fprintf(stderr, "[cola]   LMAP: %d Eintraege, %d Vertices, %d Indizes; "
                            "ARGB gesamt %d, SLEN-Streifen %d\n",
                    g_lmap_entries, g_lmap_verts, g_lmap_idx,
                    g_argb_total, g_slen_total);
        }
        if (g_cola_n >= 0) {
            g_cola_objs++;
            if (g_cola_a == g_argb_total)  g_cola_match++;
            if (g_lmap_entries > 0)        g_cola_with_lmap++;
        }
        if (g_lmap_entries > 0) g_lmap_objs++;
        g_cola_n = g_cola_a = -1;
        g_lmap_entries = g_lmap_verts = g_lmap_idx = 0;
        g_argb_total = g_slen_total = 0;
    }
    for (int k = 0; k < g_lmap_n; k++)                   /* (1144) */
        glow_recv_add(g_lmap_at[k], g_lmap_len[k], g_raw_poin, g_raw_n);
    g_lmap_n = 0;
    if (model->vertex_count > 0 && model->index_count == 0) {
        for (int i = 0; i < model->vertex_count; i++)
            model->indices[model->index_count++] = i;
        for (int si = 0; si < model->surface_count; si++) {
            if (model->surf_idx_count[si] == 0)
                model->surf_idx_count[si] = model->index_count;
        }
    }
    return offset;
}

// Global collision mesh — filled by TAG_BSPG handler, cleared on next asw_load
BSPGGeometry g_bspg = {0};

/* (1994) BSPG cells (FUN_8c0bbaa0: the u16 list at +0x18/+0x1c, indices into
 * the shared object/light table 0x8c2d3030) and the BSPT tree that finds them
 * (FUN_8c0bc1ac: 4 floats, front, back, cell). */
typedef struct { float p[4]; uint16_t front, back, cell; } CellNode;
static CellNode *s_cell_node;  static int s_cell_nodes;
static int      *s_cell_first; static int s_cells;          /* s_cells + 1 entries */
static int      *s_cell_ref;   static int s_cell_refs;      /* registry places, then light indices */
static int       s_cell_resolved;
/* (2008) the rest of the cell record: +0x02/+0x08 the objects (registry
 * places), +0x04/+0x0c the portals (polygons) and +0x10 the cell behind each */
typedef struct { int n; float *v; int to; } CellPortal;
typedef struct { int n_obj, *obj, n_portal; CellPortal *portal; int busy; } VisCell;
static VisCell  *s_vis;     static int s_vis_n;
static unsigned *s_vis_stamp; static uint8_t *s_vis_known; static int s_vis_slots;
static float (*s_vis_pos)[3];               /* where each object stood: moved by a script = cone only */
static unsigned  s_vis_now; static int s_vis_ready, s_vis_active;

static void vis_clear(void)
{
    for (int i = 0; i < s_vis_n; i++) {
        for (int k = 0; k < s_vis[i].n_portal; k++) free(s_vis[i].portal[k].v);
        free(s_vis[i].portal); free(s_vis[i].obj);
    }
    free(s_vis); free(s_vis_stamp); free(s_vis_known); free(s_vis_pos);
    s_vis_pos = NULL; s_vis = NULL; s_vis_stamp = NULL; s_vis_known = NULL;
    s_vis_n = s_vis_slots = s_vis_ready = s_vis_active = 0;
}

static void cells_clear(void)
{
    free(s_cell_node); free(s_cell_first); free(s_cell_ref);
    s_cell_node = NULL; s_cell_first = NULL; s_cell_ref = NULL;
    s_cell_nodes = s_cells = s_cell_refs = s_cell_resolved = 0;
    vis_clear();
}

static void cells_begin(int n)
{
    free(s_cell_first); free(s_cell_ref);
    s_cell_ref = NULL; s_cell_refs = 0; s_cell_resolved = 0;
    s_cell_first = (int *)calloc((size_t)n + 1, sizeof(int));
    s_cells = s_cell_first ? n : 0;
}

static void cells_add(int cell, const uint8_t *refs, int n)
{
    if (cell >= s_cells) return;
    int *r = (int *)realloc(s_cell_ref, (size_t)(s_cell_refs + n + 1) * sizeof(int));
    if (!r) { s_cells = 0; return; }
    s_cell_ref = r;
    for (int i = 0; i < n; i++) s_cell_ref[s_cell_refs++] = refs[2 * i] | refs[2 * i + 1] << 8;
    s_cell_first[cell + 1] = s_cell_refs;
}

int asw_cell_at(const float p[3])
{
    if (!s_cell_nodes || !s_cells) return -1;
    int k = 0;
    for (int guard = 0; guard <= s_cell_nodes; guard++) {
        const CellNode *n = &s_cell_node[k];
        if (!n->front && !n->back) return n->cell < s_cells ? n->cell : -1;
        k = n->p[0] * p[0] + n->p[1] * p[1] + n->p[2] * p[2] + n->p[3] < 0.0f ? n->back : n->front;
        if (k >= s_cell_nodes) return -1;
    }
    return -1;
}

int asw_cell_lights(int cell, const int **list)
{
    if (cell < 0 || cell >= s_cells) return 0;
    if (!s_cell_resolved) {                          /* registry place -> light index, once per level */
        s_cell_resolved = 1;
        for (int i = 0; i < s_cell_refs; i++) {
            int at = -1;
            for (int k = 0; k < g_asw_lights.count && at < 0; k++)
                if (g_asw_lights.lights[k].reg == s_cell_ref[i]) at = k;
            s_cell_ref[i] = at;
        }
    }
    *list = s_cell_ref + s_cell_first[cell];
    return s_cell_first[cell + 1] - s_cell_first[cell];
}

void asw_clear_bspg(void)
{
    /* (555) Der Vertexfarb-Cache zeigt auf GENAU diese Geometrie. Wird sie
     * freigegeben und der Cache nicht, benutzt das naechste Level fremde
     * Farben oder liest ueber sein Ende hinaus -- und zwar still, weil der
     * Zustandsstempel derselbe waere. */
    bspg_invalidate_vertex_colours();
    bspg_free(&g_bspg);
}

// Global pedestrian-path data — filled by TAG_WPED handler, cleared on next asw_load
WpedData g_wped = {0};

void wped_free(WpedData *wp)
{
    if (!wp) return;
    if (wp->paths) {
        for (int i = 0; i < wp->path_count; i++)
            free(wp->paths[i].points);
        free(wp->paths);
    }
    memset(wp, 0, sizeof(*wp));
}

void asw_clear_wped(void)
{
    wped_free(&g_wped);
}

// Parse a WPED section: u16 path_count, then per path:
//   u16 type, u16 flag, "POIN" FourCC, u16 point_count, point_count*12 bytes (xyz f32)
// See asw_loader.h for the ground-truthing note (FUN_8c0ba7ac).
int wped_parse(const uint8_t *data, int size, WpedData *out)
{
    memset(out, 0, sizeof(*out));
    int pos = 0;
    if (pos + 2 > size) return -1;

    uint16_t path_count;
    memcpy(&path_count, data + pos, 2); pos += 2;
    if (path_count == 0) return pos;

    out->paths = calloc(path_count, sizeof(WpedPath));
    if (!out->paths) return -1;

    int parsed = 0;
    for (int i = 0; i < (int)path_count; i++) {
        if (pos + 2 + 2 + 4 + 2 > size) break; // type + flag + "POIN" + point_count

        uint16_t type, flag, point_count;
        memcpy(&type, data + pos, 2); pos += 2;
        memcpy(&flag, data + pos, 2); pos += 2;

        uint32_t marker;
        memcpy(&marker, data + pos, 4); pos += 4;
        if (marker != TAG_POIN) {
            fprintf(stderr, "[asw] WPED: expected POIN marker at path %d, got %08x — aborting\n",
                    i, marker);
            break;
        }

        memcpy(&point_count, data + pos, 2); pos += 2;
        int point_bytes = (int)point_count * 12;
        if (point_count == 0 || pos + point_bytes > size) break;

        WpedPath *p = &out->paths[parsed];
        p->type = type;
        p->flag = flag;
        p->point_count = point_count;
        p->points = malloc((size_t)point_bytes);
        if (!p->points) break;
        memcpy(p->points, data + pos, (size_t)point_bytes);
        pos += point_bytes;
        parsed++;
    }
    out->path_count = parsed;
    return pos;
}

// Global road-node data -- see asw_loader.h's RoasNode/RoasData comment
// for the full ground-truthing note (FUN_8c0ba8d8).
RoasData g_roas = {0};

void roas_free(RoasData *rd)
{
    if (!rd) return;
    if (rd->nodes) {
        for (int i = 0; i < rd->node_count; i++)
            free(rd->nodes[i].points);
        free(rd->nodes);
    }
    memset(rd, 0, sizeof(*rd));
}

void asw_clear_roas(void)
{
    roas_free(&g_roas);
}

// ── LGTS lights ──────────────────────────────────────────────────────────────

AswLightData g_asw_lights = {0};

/* (2036) RECORD 0 OUTLIVES ITS LEVEL.  FUN_8c04c00c only sets the count of
 * the named lights (0x8c151cb4) to 0; the table 0x8c26edc8 keeps its bytes.
 * E2_HQ_2.ASW is the one level without a SUNL light, and an unbound object
 * takes record 0 whatever the count (obj+0xf8, FUN_8c0c7216): there it is
 * the first sun of the level before.  Nameless here, because a lookup by
 * name runs over the count (FUN_8c0c69dc) and finds nothing.
 * HH_SUN_LEFTOVER_OLD=1 = alt. */
static AswLight g_sun_left;
static int      g_sun_left_on;
static int      asw_first_named_sun(void)
{
    for (int i = 0; i < g_asw_lights.count; i++)
        if (g_asw_lights.lights[i].type == ASW_LIGHT_SUN && g_asw_lights.lights[i].reg < 0) return i;
    return -1;
}

void asw_clear_lights(void)
{
    int fs = asw_first_named_sun();
    if (fs >= 0) { g_sun_left = g_asw_lights.lights[fs]; g_sun_left.name[0] = 0; g_sun_left_on = 1; }
    cells_clear();
    free(g_asw_lights.lights);
    g_asw_lights.lights = NULL;
    g_asw_lights.count  = 0;
}

/* Parse one LGTS block -- see asw_loader.h for the provenance note.
 *
 * The header is a forward-compatible prefix: a u16 budget followed by up to
 * four fixed fields, and the ROM stops early the moment the budget hits zero
 * (FUN_8c0b9df8 decrements it after each one). Every shipped file carries a
 * budget of 10 and therefore all four fields -- but the early-out is why files
 * from an older exporter would still load, so it is reproduced rather than
 * hardcoded to 26 bytes.
 *
 * After the header comes a sub-tag stream terminated by LGTE. */
int lgts_parse_block(const uint8_t *data, int offset, int size, AswLight *out)
{
    if (!data || !out || offset + 2 > size) return -1;
    memset(out, 0, sizeof(*out));
    out->intensity = 1.0f;

    uint16_t budget;
    memcpy(&budget, data + offset, 2);
    offset += 2;

    /* Fixed prefix, in the ROM's order: two flag bytes then two colours. */
    if (budget > 0 && offset + 1 <= size) { out->flag_1d = data[offset]; offset += 1; budget--; }
    if (budget > 0 && offset + 1 <= size) { out->flag_1e = data[offset]; offset += 1; budget--; }
    if (budget > 0 && offset + 12 <= size) { memcpy(out->colour,   data + offset, 12); offset += 12; budget--; }
    if (budget > 0 && offset + 12 <= size) { memcpy(out->colour_b, data + offset, 12); offset += 12; budget--; }

    while (offset + 4 <= size) {
        uint32_t tag;
        memcpy(&tag, data + offset, 4);
        offset += 4;

        switch (tag) {
        case TAG_LGTE:                       /* terminator */
            return offset;

        case TAG_OMNI: out->type = ASW_LIGHT_OMNI; break;
        case TAG_SPOT: out->type = ASW_LIGHT_SPOT; break;
        case TAG_DIRE: out->type = ASW_LIGHT_DIRE; break;
        case TAG_SUN_: out->type = ASW_LIGHT_SUN;  break;

        case TAG_NAME: {
            if (offset + 2 > size) return -1;
            uint16_t len;
            memcpy(&len, data + offset, 2);
            offset += 2;
            if (offset + (int)len > size) return -1;
            int n = (int)len < (int)sizeof(out->name) ? (int)len : (int)sizeof(out->name) - 1;
            memcpy(out->name, data + offset, n);
            out->name[n] = '\0';
            offset += len;
            break;
        }

        case TAG_COLO:
            if (offset + 12 > size) return -1;
            memcpy(out->colour, data + offset, 12);
            offset += 12;
            break;

        case TAG_POSI:
            if (offset + 12 > size) return -1;
            memcpy(out->pos, data + offset, 12);
            out->has_pos = 1;
            offset += 12;
            break;

        case TAG_NOPO:                       /* direction *and* position */
            if (offset + 24 > size) return -1;
            memcpy(out->dir, data + offset,      12);
            memcpy(out->pos, data + offset + 12, 12);
            out->has_dir = out->has_pos = 1;
            offset += 24;
            break;

        case TAG_NODE:                       /* (1226) bone slot, see AswLight.node */
            if (offset + 2 > size) return -1;
            memcpy(&out->node, data + offset, 2);
            offset += 2;
            break;
        case TAG_ROGR:
            if (offset + 1 > size) return -1;
            out->rogr = data[offset];
            offset += 1;
            break;

        case TAG_HOTS: if (offset+4 > size) return -1; memcpy(&out->hotspot,   data+offset, 4); offset += 4; break;
        case TAG_FALL: if (offset+4 > size) return -1; memcpy(&out->falloff,   data+offset, 4); offset += 4; break;
        case TAG_INTE: if (offset+4 > size) return -1; memcpy(&out->intensity, data+offset, 4); offset += 4; break;
        case TAG_CONT: if (offset+4 > size) return -1; memcpy(&out->contrast,  data+offset, 4); offset += 4; break;
        case TAG_FASR: if (offset+4 > size) return -1; memcpy(&out->far_start, data+offset, 4); offset += 4; break;
        case TAG_FAER: if (offset+4 > size) return -1; memcpy(&out->far_end,   data+offset, 4); offset += 4; break;
        case TAG_NAER: if (offset+4 > size) return -1; memcpy(&out->near_end,  data+offset, 4); offset += 4; break;

        case TAG_LGAN: {
            /* (1750) brightness over time, see light_anim.h */
            int len = light_anim_parse(&out->anim, data + offset, size - offset);
            if (len < 0) return -1;
            offset += len;
            out->has_anim = 1;
            break;
        }

        default:
            return -1;                       /* unknown sub-tag: refuse, don't guess */
        }
    }
    return -1;
}

/* Append one parsed light to g_asw_lights. */
static void asw_add_light(const AswLight *l)
{
    AswLight *grown = (AswLight *)realloc(g_asw_lights.lights,
                                          (size_t)(g_asw_lights.count + 1) * sizeof(AswLight));
    if (!grown) return;
    g_asw_lights.lights = grown;
    g_asw_lights.lights[g_asw_lights.count++] = *l;
}

// Parse one ROAS node and append it to 'out'. See asw_loader.h for the
// full byte-layout note. Returns bytes consumed (>=2), or <0 on error.
int roas_parse_node(const uint8_t *data, int size, RoasData *out)
{
    int pos = 0;
    if (pos + 2 > size) return -1;

    uint16_t flag;
    memcpy(&flag, data + pos, 2); pos += 2;

    RoasNode node;
    memset(&node, 0, sizeof(node));

    if (flag != 0) {
        if (pos + 29 > size) return -1;
        memcpy(node.header, data + pos, 29);
        pos += 29;

        // Sub-tag loop: POIN (points) / 2BOX (bounding box) / ROAE (terminator)
        for (int guard = 0; guard < 32; guard++) {
            if (pos + 4 > size) break;
            uint32_t tag;
            memcpy(&tag, data + pos, 4);

            if (tag == TAG_POIN) {
                if (pos + 4 + 2 > size) break;
                uint16_t point_count;
                memcpy(&point_count, data + pos + 4, 2);
                int point_bytes = (int)point_count * 12;
                if (pos + 4 + 2 + point_bytes > size) break;
                free(node.points); // in case of a malformed 2nd POIN sub-tag
                node.points = malloc((size_t)point_bytes);
                if (node.points) {
                    memcpy(node.points, data + pos + 6, (size_t)point_bytes);
                    node.point_count = point_count;
                }
                pos += 4 + 2 + point_bytes;
            } else if (tag == TAG_2BOX) {
                if (pos + 4 + 16 > size) break;
                memcpy(node.bbox, data + pos + 4, 16);
                node.has_bbox = 1;
                pos += 4 + 16;
            } else if (tag == TAG_ROAE) {
                pos += 4;
                break;
            } else {
                fprintf(stderr, "[asw] ROAS: unexpected sub-tag %08x at node offset %d\n",
                        tag, pos);
                break;
            }
        }
    }

    RoasNode *grown = realloc(out->nodes, (size_t)(out->node_count + 1) * sizeof(RoasNode));
    if (!grown) {
        free(node.points);
        return pos;
    }
    out->nodes = grown;
    out->nodes[out->node_count] = node;
    out->node_count++;
    return pos;
}

// 27 BSPG sub-object tags (from FUN_8c0bdd40 dispatch table)
const uint32_t bspg_sub_tags[27] = {
    TAG_NAME,  // 0  — object name (string)
    TAG_OBLI,  // 1  — oblique/transform data (FUN_8c0b8638)
    TAG_ALPA,  // 2  — alpha/transparency (1 byte)
    TAG_SHAD,  // 3  — shadow (u16 count + optional u16)
    TAG_2DOB,  // 4  — 2D object (FUN_8c0b885a)
    TAG_3DND,  // 5  — 3D node flag (local_28[1] = 0)
    TAG_2DND,  // 6  — 2D node flag (local_28[1] = 1)
    TAG_2DPS,  // 7  — 2D polygon strip (flags + 12 bytes)
    TAG_LINK,  // 8  — link/hierarchy (u16 count + u32 array of surface indices)
    TAG_UVVE,  // 9  — UV vertex data (u16 count + 8-byte entries)
    TAG_UVAN,  // 10 — UV animation (complex: u16 + alloc 0x18 struct + per-entry data)
    TAG_ARGB,  // 11 — alpha RGB color (u16 count + u32 array)
    TAG_NVER,  // 12 — normal vertex (u16 count + f32*3 array)
    TAG_NLNK,  // 13 — normal link (u16 count + u32 array)
    TAG_NOLK,  // 14 — normal lookup (u16 count + u32 array)
    TAG_POIN,  // 15 — points/vertices (u16 count + f32*3 array via FUN_8c0b8a06)
    TAG_BPNT,  // 16 — bone point (u16 count + data via FUN_8c0b8a06)
    TAG_BWGT,  // 17 — bone weight (u16 count + 16-byte bone-weight entries)
    TAG_BLNK,  // 18 — bone link (u16 count + u32 array)
    TAG_SURF,  // 19 — surface (u16 count + 16-byte surface entries)
    TAG_SURS,  // 20 — surface sub-data (increments counter, calls FUN_8c0b935c)
    TAG_MIXS,  // 21 — mix surface (FUN_8c0bf1bc)
    TAG_C2NI,  // 22 — C2 normal index (error: not supported)
    TAG_N2CI,  // 23 — normal-to-C2 index (error: not supported)
    TAG_OBJE,  // 24 — object entry marker (increments counter, terminates)
    TAG_COLA,  // 25 — collision data (0xf8-byte struct with vertex arrays)
    TAG_VALP,  // 26 — value palette (no-op)
};

void bspg_free(BSPGGeometry *geo)
{
    if (geo->vertices) { free(geo->vertices); geo->vertices = NULL; }
    if (geo->normals) { free(geo->normals); geo->normals = NULL; }
    if (geo->indices) { free(geo->indices); geo->indices = NULL; }
    if (geo->face_vert_counts) { free(geo->face_vert_counts); geo->face_vert_counts = NULL; }
    if (geo->face_indices_ptr) { free(geo->face_indices_ptr); geo->face_indices_ptr = NULL; }
    if (geo->pair8_data) { free(geo->pair8_data); geo->pair8_data = NULL; }
    if (geo->pair13_data) { free(geo->pair13_data); geo->pair13_data = NULL; }
    if (geo->pair14_data) { free(geo->pair14_data); geo->pair14_data = NULL; }
    if (geo->pair18_data) { free(geo->pair18_data); geo->pair18_data = NULL; }
    if (geo->pair8b_data) { free(geo->pair8b_data); geo->pair8b_data = NULL; }
    if (geo->pair9_data) { free(geo->pair9_data); geo->pair9_data = NULL; }
    if (geo->type_indices) { free(geo->type_indices); geo->type_indices = NULL; }
    if (geo->subobjs) {
        for (int i = 0; i < geo->subobj_count; i++)
            bspg_subobj_free(&geo->subobjs[i]);
        free(geo->subobjs);
        geo->subobjs = NULL;
    }
    if (geo->raw_payload) { free(geo->raw_payload); geo->raw_payload = NULL; }
    if (geo->compact_subobjs) { free(geo->compact_subobjs); geo->compact_subobjs = NULL; }
    if (geo->bspt_planes) { free(geo->bspt_planes); geo->bspt_planes = NULL; }
    if (geo->gbsp_raw) { free(geo->gbsp_raw); geo->gbsp_raw = NULL; }
    if (geo->coll_polys) {
        for (int i = 0; i < geo->coll_poly_count; i++) {
            BspgCollPoly *cp = &geo->coll_polys[i];
            if (cp->sub_polys) {
                for (int j = 0; j < cp->n_sub_polys; j++)
                    free(cp->sub_polys[j].verts);
                free(cp->sub_polys);
            }
        }
        free(geo->coll_polys);
        geo->coll_polys = NULL;
    }
    memset(geo, 0, sizeof(*geo));
}

// Match a 4-byte tag against the 27 entry dispatch table.
// Returns the case index (0-26) on match, or -1 if no match.
static int bspg_dispatch_match(uint32_t tag)
{
    for (int i = 0; i < 27; i++) {
        if (tag == bspg_sub_tags[i])
            return i;
    }
    return -1;
}

// Read a 4-byte tag from the data stream at *offset.
// Returns the tag value, advancing offset by 4.
static uint32_t read_tag(const uint8_t *data, int *offset)
{
    uint32_t tag;
    memcpy(&tag, data + *offset, 4);
    *offset += 4;
    return tag;
}

// Read a u16 from the data stream at *offset, advancing offset by 2.
static uint16_t read_u16(const uint8_t *data, int *offset, int total)
{
    if (*offset + 2 > total) return 0;
    uint16_t v;
    memcpy(&v, data + *offset, 2);
    *offset += 2;
    return v;
}

// Read a block of raw bytes from the stream.
static int read_block(const uint8_t *data, int *offset, int total, void *dst, int size)
{
    if (*offset + size > total) return -1;
    memcpy(dst, data + *offset, size);
    *offset += size;
    return 0;
}

// Allocate and copy a block from the stream, storing the pointer.
static void *read_alloc_block(const uint8_t *data, int *offset, int total, int elem_size, int count)
{
    int bytes = elem_size * count;
    if (bytes <= 0 || *offset + bytes > total) return NULL;
    void *p = malloc(bytes);
    if (p) {
        memcpy(p, data + *offset, bytes);
        *offset += bytes;
    }
    return p;
}

// Parse a tagged sub-object data stream (the 27-entry FUN_8c0bdd40 dispatch).
// Reads tags from 'data' starting at *offset, processes each tag's payload,
// and stores results in 'out'. Stops when TAG_OBJE (case 24) is encountered
// or the stream ends. Returns the bytes consumed, or <0 on error.
// 'out' must be zeroed before calling.
int bspg_parse_subobj_stream(const uint8_t *data, int size, int *offset,
                              BSPGSubObject *out)
{
    while (*offset + 4 <= size) {
        uint32_t tag = read_tag(data, offset);
        int idx = bspg_dispatch_match(tag);
        if (idx < 0) {
            // Unknown tag — rewind and stop
            *offset -= 4;
            return 0;
        }

        switch (idx) {
        case 0: // NAME
            out->name_count = read_u16(data, offset, size);
            if (out->name_count > 0) {
                out->name_data = (uint8_t *)read_alloc_block(data, offset, size, 1, out->name_count);
            }
            break;

        case 1: // OBLI — FUN_8c0b8638: u16 fc + 0..4 cond. bytes + u16 count2 + u16 num_floats + count2*num_floats*4
            {
                uint16_t fc = read_u16(data, offset, size);
                if (fc != 0) {
                    int extra = (fc == 4) ? 4 : (int)fc; // fc==4 reads 1 pre-byte + fc-1 = 4 total
                    if (extra > 4) extra = 4;
                    for (int ei = 0; ei < extra && *offset < size; ei++)
                        (*offset)++;
                }
                uint16_t count2    = read_u16(data, offset, size);
                uint16_t num_floats = read_u16(data, offset, size);
                if (num_floats > 4) num_floats = 4;
                out->obli_count = count2;
                out->obli_data = (float *)read_alloc_block(data, offset, size, 4, count2 * num_floats);
            }
            break;

        case 2: // ALPA — alpha byte
            read_block(data, offset, size, &out->alpha, 1);
            break;

        case 3: // SHAD — shadow data
            out->shadow_u1 = read_u16(data, offset, size);
            if (out->shadow_u1 != 0)
                out->shadow_u2 = read_u16(data, offset, size);
            break;

        case 4: // 2DOB — FUN_8c0b885a: read u16 flag; if != 0 read another u16
            {
                uint16_t flag = read_u16(data, offset, size);
                if (flag != 0)
                    read_u16(data, offset, size);
                out->has_2dob = 1;
            }
            break;

        case 5: // 3DND — 3D node flag (clear)
            out->is_3d = 0;
            break;

        case 6: // 2DND — 2D node flag (set)
            out->is_3d = 1;
            break;

        case 7: // 2DPS — 2D polygon strip
            out->is_3d = 1;
            out->is_2dps = 1;
            read_block(data, offset, size, out->ps_data, 12);
            break;

        case 8: // LINK — FUN_8c0ba380: count * 4 bytes (two u16s per slot)
            out->link_count = read_u16(data, offset, size);
            out->link_data = (uint16_t *)read_alloc_block(data, offset, size, 4, out->link_count);
            break;

        case 9: // UVVE — UV data (8-byte entries: u16 pair + 4-byte float pair)
            out->uvve_count = read_u16(data, offset, size);
            out->uvve_data = (uint8_t *)read_alloc_block(data, offset, size, 8, out->uvve_count);
            break;

        case 10: // UVAN — UV animation
            {
                int saved = *offset;
                // Complex: allocate 0x18 struct, read u16 pairs
                // For now, estimate size and skip
                uint16_t uvan_count = read_u16(data, offset, size);
                int skip = uvan_count * 8; // estimate
                *offset = saved + 2 + skip;
                if (*offset > size) *offset = size;
            }
            break;

        case 11: // ARGB — color data
            out->argb_count = read_u16(data, offset, size);
            out->argb_data = (uint32_t *)read_alloc_block(data, offset, size, 4, out->argb_count);
            break;

        case 12: // NVER — normal vectors
            out->nver_count = read_u16(data, offset, size);
            out->nver_data = (float *)read_alloc_block(data, offset, size, 12, out->nver_count);
            break;

        case 13: // NLNK — normal link
            out->nlnk_count = read_u16(data, offset, size);
            out->nlnk_data = (uint32_t *)read_alloc_block(data, offset, size, 4, out->nlnk_count);
            break;

        case 14: // NOLK — normal lookup
            out->nolk_count = read_u16(data, offset, size);
            out->nolk_data = (uint32_t *)read_alloc_block(data, offset, size, 4, out->nolk_count);
            break;

        case 15: // POIN — vertex positions
            out->poin_count = read_u16(data, offset, size);
            out->poin_data = (float *)read_alloc_block(data, offset, size, 12, out->poin_count);
            break;

        case 16: // BPNT — bone point
            out->bpnt_count = read_u16(data, offset, size);
            out->bpnt_data = (float *)read_alloc_block(data, offset, size, 12, out->bpnt_count);
            break;

        case 17: // BWGT — variable per entry: u16 + f32 + u16 child_cnt + child_cnt*(u16+f32) = 8+child*6
            {
                out->bwgt_count = read_u16(data, offset, size);
                for (uint16_t bwi = 0; bwi < out->bwgt_count && *offset + 8 <= size; bwi++) {
                    *offset += 2; // u16 bone_idx
                    *offset += 4; // f32 weight
                    uint16_t child_cnt = read_u16(data, offset, size);
                    int cbytes = (int)child_cnt * 6; // child_cnt * (u16 + f32)
                    if (*offset + cbytes > size) { *offset = size; break; }
                    *offset += cbytes;
                }
            }
            break;

        case 18: // BLNK — bone link
            out->blnk_count = read_u16(data, offset, size);
            out->blnk_data = (uint32_t *)read_alloc_block(data, offset, size, 4, out->blnk_count);
            break;

        case 19: // SURF — NOT a "count + count*16-byte entries" array (that
            // was an unconfirmed old guess). Ground truth, confirmed both
            // against the already-correct sibling handler at this file's
            // TAG_SURF case (used for ASW inline mesh parsing) and against
            // real BACKDROP_GASSTATION.ABD bytes (SURF's own payload is
            // exactly 2 bytes, with SURS immediately following): SURF is
            // just a plain `u16 surface_count` telling the following loop
            // how many SURS/SLEN/SIND/.../SURE blocks to expect -- no bulk
            // per-surface array here at all. `surf_data` is kept (always
            // NULL now) only so existing readers of this struct don't need
            // changing.
            out->surf_count = read_u16(data, offset, size);
            break;

        case 20: // SURS — surface sub-data. Real DC behavior (FUN_8c0b935c,
            // the shared SURF/SIND reader already ground-truthed for AOB
            // parsing) reads a whole SLEN/SIND/FILT/BILI/TEXT/NFOG/SURE
            // sub-stream inline here -- none of those 7 tags are in the
            // 27-entry bspg_sub_tags[] table, so without consuming them
            // here the outer loop's "unknown tag" rewind-and-stop would
            // truncate the parse at the very first SLEN. Byte-exact
            // formats confirmed against real BACKDROP_GASSTATION.ABD
            // (see AGENTS.md's Backdrop write-up): SLEN = u16 count + count
            // bytes; SIND = u16 count + count*6 bytes; TEXT = u16 len +
            // len bytes; FILT/BILI/NFOG/SURE = 0 bytes each. Discarded for
            // now (not yet stored/rendered), matching this function's
            // existing "known but not consumed" pattern for UVAN/MIXS.
            out->surs_count++;
            {
            BSPGSurface *sf = (out->n_surfaces < BSPG_MAX_SURS)
                            ? &out->surfaces[out->n_surfaces++] : NULL;
            while (*offset + 4 <= size) {
                uint32_t sub = read_tag(data, offset);
                if (sub == TAG_SLEN) {
                    uint16_t n = read_u16(data, offset, size);
                    if (sf && *offset + n <= size) {
                        int keep = n < BSPG_MAX_SLEN ? n : BSPG_MAX_SLEN;
                        memcpy(sf->strip_lens, data + *offset, (size_t)keep);
                        sf->n_strips = keep;
                    }
                    *offset += n;
                } else if (sub == TAG_SIND) {
                    uint16_t n = read_u16(data, offset, size);
                    if (sf && n > 0 && *offset + (int)n * 6 <= size) {
                        sf->sind = (uint16_t *)malloc((size_t)n * 3 * 2);
                        if (sf->sind) {
                            memcpy(sf->sind, data + *offset, (size_t)n * 6);
                            sf->n_corners = n;
                        }
                    }
                    *offset += (int)n * 6;
                } else if (sub == TAG_TEXT) {
                    uint16_t n = read_u16(data, offset, size);
                    if (sf && *offset + n <= size) {
                        int keep = n < (int)sizeof(sf->texture) - 1
                                 ? n : (int)sizeof(sf->texture) - 1;
                        memcpy(sf->texture, data + *offset, (size_t)keep);
                        sf->texture[keep] = 0;
                    }
                    *offset += n;
                } else if (sub == TAG_NFOG) {
                    if (sf) sf->nofog = 1;                 /* (2069) */
                } else if (sub == TAG_FILT || sub == TAG_BILI ||
                           sub == TAG_SURE ||
                           sub == TAG_COLO) {
                    // zero-payload markers (COLO confirmed via
                    // BACKDROP_LEILA_IN.ABD, which has a real COLO between
                    // SLEN and SURE -- same already-known 0-byte marker
                    // documented elsewhere in this file for ASW inline mesh)
                } else {
                    // Not part of this sub-stream (e.g. UVVE/ARGB/POIN/OBJE,
                    // which ARE in the 27-entry table) -- rewind and let the
                    // outer dispatch loop handle it.
                    *offset -= 4;
                    break;
                }
                if (*offset > size) { *offset = size; break; }
            }
            }
            break;

        case 21: // MIXS — mix surface
            // FUN_8c0bf1bc handles this; skip for now
            break;

        case 22: // C2NI — terminates sub-object (same as OBJE per Ghidra fall-through)
        case 23: // N2CI — terminates sub-object (same as OBJE per Ghidra fall-through)
            out->terminated = 1;
            return *offset;

        case 24: // OBJE — end of sub-object
            out->terminated = 1;
            return *offset; // success

        case 25: // COLA — collision data
            // Allocates 0xf8-byte struct, reads ~30 u16 fields + float arrays
            {
                // COLA reads: 7 u16 fields, then a loop, then a big float array
                uint16_t cola_u1 = read_u16(data, offset, size); // +4
                uint16_t cola_u2 = read_u16(data, offset, size); // +0
                read_u16(data, offset, size); // +0xdc
                read_u16(data, offset, size); // +0xc8
                read_u16(data, offset, size); // +0xcc
                read_u16(data, offset, size); // +0xd0
                read_u16(data, offset, size); // +0xec
                uint16_t cola_extra = read_u16(data, offset, size);
                // Loop: cola_u2 iterations, each reads 3 u16 values
                for (uint16_t ci = 0; ci < cola_u2 && *offset + 6 <= size; ci++) {
                    *offset += 6; // skip 3 u16s
                }
                // Big float array: (cola_u2 + 1) * cola_u1 * 4 bytes
                int float_count = (cola_u2 + 1) * cola_u1;
                *offset += float_count * 4;
                if (*offset > size) *offset = size;
                (void)cola_extra;
            }
            break;

        case 26: // VALP — no-op
            break;
        }
    }
    return *offset;
}

// Free a BSPGSubObject's dynamically allocated members
void bspg_subobj_free(BSPGSubObject *so)
{
    free(so->name_data);   so->name_data = NULL;
    free(so->obli_data);   so->obli_data = NULL;
    for (int q = 0; q < so->n_surfaces; q++) {
        free(so->surfaces[q].sind);
        so->surfaces[q].sind = NULL;
    }
    so->n_surfaces = 0;
    free(so->link_data);   so->link_data = NULL;
    free(so->uvve_data);   so->uvve_data = NULL;
    free(so->argb_data);   so->argb_data = NULL;
    free(so->nver_data);   so->nver_data = NULL;
    free(so->nlnk_data);   so->nlnk_data = NULL;
    free(so->nolk_data);   so->nolk_data = NULL;
    free(so->poin_data);   so->poin_data = NULL;
    free(so->bpnt_data);   so->bpnt_data = NULL;
    free(so->blnk_data);   so->blnk_data = NULL;
    free(so->surf_data);   so->surf_data = NULL;
    memset(so, 0, sizeof(*so));
}

BackdropData g_backdrop = {0};

void backdrop_free(BackdropData *bd)
{
    if (bd->subobjs) {
        BSPGSubObject *arr = (BSPGSubObject *)bd->subobjs;
        for (int i = 0; i < bd->subobj_count; i++)
            bspg_subobj_free(&arr[i]);
        free(arr);
    }
    memset(bd, 0, sizeof(*bd));
}

void asw_clear_backdrop(void)
{
    backdrop_free(&g_backdrop);
}

// Parse a Backdrop (.abd) file: BACK -> BCOL -> OBJS+NAME -> one or more
// SubObject geometry blocks (FUN_8c0bdd40 dispatch, reused via
// bspg_parse_subobj_stream()) -> EOF_ -> USRN/USRC artist-credit metadata.
// Byte-exact against real BACKDROP_GASSTATION.ABD (871 bytes) -- see
// AGENTS.md's Backdrop write-up for the full derivation. Ground truth for
// FUN_8c0b9a24's exact case-0/1/2/3 boundaries (e.g. whether multiple
// SubObject blocks can follow one OBJS+NAME, or one OBJS+NAME precedes
// each) is not confirmed -- this parser loops on SubObject blocks until
// EOF_ is seen, which matches the one real sample file (a single block).
int abd_parse(const uint8_t *data, int size, BackdropData *out)
{
    memset(out, 0, sizeof(*out));
    int offset = 0;

    if (offset + 4 > size || read_tag(data, &offset) != TAG_BACK) return -1;
    for (int i = 0; i < 3; i++)
        out->back_floats[i] = read_float(data, &offset, size);

    if (offset + 4 > size || read_tag(data, &offset) != TAG_BCOL) return -1;
    {
        uint16_t count = read_u16(data, &offset, size);
        out->bcol_count = count;
        for (int i = 0; i < count; i++) {
            float r = read_float(data, &offset, size);
            float g = read_float(data, &offset, size);
            float b = read_float(data, &offset, size);
            if (i < 8) {
                out->bcol_colors[i][0] = r;
                out->bcol_colors[i][1] = g;
                out->bcol_colors[i][2] = b;
            }
        }
    }

    if (offset + 4 > size || read_tag(data, &offset) != TAG_OBJS) return -1;
    if (offset + 4 > size || read_tag(data, &offset) != TAG_NAME) return -1;
    {
        uint16_t len = read_u16(data, &offset, size);
        int copy = len;
        if (copy > (int)sizeof(out->name) - 1) copy = sizeof(out->name) - 1;
        if (offset + copy <= size) memcpy(out->name, data + offset, copy);
        out->name[copy] = '\0';
        offset += len;
    }

    // One or more SubObject geometry blocks, until EOF_ or the stream ends.
    BSPGSubObject *subobjs = NULL;
    int subobj_count = 0;
    while (offset + 4 <= size) {
        uint32_t peek;
        memcpy(&peek, data + offset, 4);
        if (peek == TAG_EOF_) { offset += 4; break; }

        BSPGSubObject so;
        memset(&so, 0, sizeof(so));
        int before = offset;
        bspg_parse_subobj_stream(data, size, &offset, &so);
        if (offset == before) { bspg_subobj_free(&so); break; } // no progress, avoid infinite loop

        BSPGSubObject *grown = realloc(subobjs, (size_t)(subobj_count + 1) * sizeof(BSPGSubObject));
        if (!grown) { bspg_subobj_free(&so); break; }
        subobjs = grown;
        subobjs[subobj_count++] = so;
    }
    out->subobjs = subobjs;
    out->subobj_count = subobj_count;

    // USRN/USRC artist-credit metadata (optional trailer, u16 len + string each)
    while (offset + 4 <= size) {
        uint32_t tag;
        memcpy(&tag, data + offset, 4);
        if (tag != TAG_USRN && tag != TAG_USRC) break;
        offset += 4;
        uint16_t len = read_u16(data, &offset, size);
        offset += len;
    }

    return offset;
}

int bspg_parse(const uint8_t *data, int size, BSPGGeometry *geo)
{
    memset(geo, 0, sizeof(*geo));
    if (size < 2) return -1;

    // FUN_8c0bbaa0: u16 poly_count, then per-polygon:
    //   u16 n_obj + n_obj×u16, u16 n_shad + n_shad×u16, u16 n_dyn + n_dyn×u16,
    //   u16 n_sub_polys, per-sub-poly: u32 vert_count + vert_count×12 (xyz f32),
    //   n_sub_polys × u16 extra
    int pos = 0;
    uint16_t poly_count;
    memcpy(&poly_count, data + pos, 2); pos += 2;

    geo->sub_obj_count = poly_count;
    geo->coll_poly_count = (int)poly_count;

    if (poly_count == 0)
        return pos;

    geo->coll_polys = (BspgCollPoly *)calloc(poly_count, sizeof(BspgCollPoly));
    if (!geo->coll_polys) return -1;
    cells_begin(poly_count);
    vis_clear();
    s_vis = (VisCell *)calloc(poly_count, sizeof(VisCell));
    s_vis_n = s_vis ? poly_count : 0;

    for (int pi = 0; pi < (int)poly_count; pi++) {
        if (pos + 2 > size) goto truncated;
        uint16_t n_obj;
        memcpy(&n_obj, data + pos, 2); pos += 2;
        if (pos + n_obj * 2 > size) goto truncated;
        if (s_vis && n_obj && (s_vis[pi].obj = (int *)malloc((size_t)n_obj * sizeof(int)))) {     /* (2008) */
            for (int q = 0; q < n_obj; q++) s_vis[pi].obj[q] = data[pos + 2 * q] | data[pos + 2 * q + 1] << 8;
            s_vis[pi].n_obj = n_obj;
        }
        pos += n_obj * 2;

        if (pos + 2 > size) goto truncated;
        uint16_t n_shad;
        memcpy(&n_shad, data + pos, 2); pos += 2;
        if (pos + n_shad * 2 > size) goto truncated;
        cells_add(pi, data + pos, n_shad);   /* (1994) these are the cell's lights */
        pos += n_shad * 2;

        if (pos + 2 > size) goto truncated;
        uint16_t n_dyn;
        memcpy(&n_dyn, data + pos, 2); pos += 2;
        if (pos + n_dyn * 2 > size) goto truncated;
        pos += n_dyn * 2;

        if (pos + 2 > size) goto truncated;
        uint16_t n_sub;
        memcpy(&n_sub, data + pos, 2); pos += 2;

        BspgCollPoly *cp = &geo->coll_polys[pi];
        cp->n_sub_polys = (int)n_sub;
        if (n_sub > 0) {
            cp->sub_polys = (BspgSubPoly *)calloc(n_sub, sizeof(BspgSubPoly));
            if (!cp->sub_polys) goto truncated;
            for (int si = 0; si < (int)n_sub; si++) {
                if (pos + 4 > size) goto truncated;
                uint32_t vc;
                memcpy(&vc, data + pos, 4); pos += 4;
                BspgSubPoly *sp = &cp->sub_polys[si];
                sp->vert_count = (int)vc;
                if (vc > 0 && vc < 65536) {
                    if (pos + (int)vc * 12 > size) goto truncated;
                    sp->verts = (float *)malloc(vc * 12);
                    if (sp->verts)
                        memcpy(sp->verts, data + pos, vc * 12);
                }
                pos += (int)vc * 12;
            }
        }
        // n_sub_polys × u16 extra data
        if (pos + (int)n_sub * 2 > size) goto truncated;
        if (s_vis && n_sub && (s_vis[pi].portal = (CellPortal *)calloc(n_sub, sizeof(CellPortal)))) {   /* (2008) */
            s_vis[pi].n_portal = n_sub;
            for (int q = 0; q < (int)n_sub; q++) {
                const BspgSubPoly *sp = &cp->sub_polys[q];
                CellPortal *P = &s_vis[pi].portal[q];
                P->to = data[pos + 2 * q] | data[pos + 2 * q + 1] << 8;
                if (sp->verts && sp->vert_count >= 3 && sp->vert_count <= 32 && (P->v = (float *)malloc((size_t)sp->vert_count * 12))) {
                    memcpy(P->v, sp->verts, (size_t)sp->vert_count * 12); P->n = sp->vert_count;
                }
            }
        }
        pos += (int)n_sub * 2;
    }

    fprintf(stderr, "[asw] BSPG: %d collision polygons, %d bytes consumed\n",
            (int)poly_count, pos);
    return pos;

truncated:
    fprintf(stderr, "[asw] BSPG: truncated at pos=%d (size=%d)\n", pos, size);
    return pos;
}

/* LOD cull pass: after loading, hide all but the highest-numbered LOD per base name.
   Naming convention: LODdummy_BaseName = level 0 (invisible proxy),
   LOD1_BaseName = level 1 (lowest mesh), LOD2_ = level 2, etc.
   For objects in a group, only the highest level stays visible. */
/* (415) Stufe und Grundnamen aus dem Objektnamen. Bis hierher verlangte
 * `lod_cull_pass()`, dass der Name MIT `LOD` beginnt. Gemessen: in
 * `BEACHAREA` tragen 1296 Objekte `LOD` im Namen und die Heuristik erkennt
 * **382** -- die uebrigen heissen `O2F_LOD1_tree_trunk01`, also mit Praefix.
 * In `FACTORYAREA` (1018 von 1037) und `MALL_GARAGE` (88 von 88) faellt das
 * nicht auf, weshalb es nie jemandem aufgefallen ist.
 *
 * `HH_ASW_LODNAME=1` laesst auch das eingebettete `_LOD<n>_` gelten. Vorgabe
 * ist AUS, und zwar nicht aus Vorsicht allein: die Heuristik behaelt je
 * Grundnamen die HOECHSTE Stufe, und ob das richtig ist, steht nicht fest --
 * die Stufen in der Datei (LODO) stimmen mit den Namen so gut wie nie
 * ueberein (BEACHAREA 3 von 877). Mehr Objekte zu erkennen heisst also
 * zunaechst nur, eine ungeprueste Regel auf mehr Faelle anzuwenden. */
static int lod_level_from_name(const char *name, char *base, size_t bsz)
{
    int n; char sfx[64];
    if (!strncasecmp(name, "LODdummy_", 9)) {
        snprintf(base, bsz, "%s", name + 9);
        return 0;
    }
    if (sscanf(name, "LOD%d_%63s", &n, sfx) == 2 && n > 0) {
        snprintf(base, bsz, "%s", sfx);
        return n;
    }
    static int embedded = -1;
    if (embedded < 0) {
        const char *e = getenv("HH_ASW_LODNAME");
        embedded = (e && e[0] == '1') ? 1 : 0;
    }
    if (embedded) {
        const char *u = strcasestr(name, "_LOD");
        if (u) {
            if (!strncasecmp(u, "_LODdummy_", 10)) {
                snprintf(base, bsz, "%s", u + 10);
                return 0;
            }
            if (sscanf(u, "_LOD%d_%63s", &n, sfx) == 2 && n > 0) {
                snprintf(base, bsz, "%s", sfx);
                return n;
            }
        }
    }
    return -1;
}

static void lod_cull_pass(ObjectManager *mgr, int start)
{
    int end = mgr->count;
    if (start >= end) return;

    typedef struct { char base[64]; int max_level; } LodGroup;
    int cap = end - start;
    LodGroup *groups = calloc(cap, sizeof(LodGroup));
    if (!groups) return;
    int n_groups = 0;

    /* First pass: determine max LOD level per base name. */
    for (int i = start; i < end; i++) {
        GameObject *obj = mgr->slots[i];
        if (!obj || !(obj->flags & OBJ_FLAG_ACTIVE)) continue;

        char base[64] = {0};
        int level = lod_level_from_name(obj->name, base, sizeof(base));
        if (level < 0) continue;

        int g = -1;
        for (int j = 0; j < n_groups; j++) {
            if (strcasecmp(groups[j].base, base) == 0) { g = j; break; }
        }
        if (g < 0 && n_groups < cap) {
            g = n_groups++;
            strncpy(groups[g].base, base, sizeof(groups[g].base) - 1);
            groups[g].max_level = level;
        } else if (g >= 0 && level > groups[g].max_level) {
            groups[g].max_level = level;
        }
    }

    /* (415) Wieviele Objekte erkennt diese Namensheuristik ueberhaupt?
     * Sie verlangt, dass der Name MIT `LOD` beginnt -- im Korpus heissen
     * die Objekte aber `O2F_LOD1_tree_trunk01`, mit Praefix. */
    {
        int with_lod = 0, matched = 0;
        for (int i = start; i < end; i++) {
            GameObject *o = mgr->slots[i];
            if (!o) continue;
            if (strcasestr(o->name, "LOD")) with_lod++;
            /* Dieselbe Funktion fragen, die auch entscheidet -- der
             * Zaehler hatte anfangs seine eigene Kopie der Regel und
             * meldete deshalb auch mit eingeschaltetem Schalter noch die
             * alte Zahl. Ein Zaehler, der etwas anderes misst als der
             * Code tut, ist schlimmer als keiner. */
            char b2[64];
            if (lod_level_from_name(o->name, b2, sizeof(b2)) >= 0) matched++;
        }
        if (with_lod)
            fprintf(stderr, "[asw] LOD-Namensheuristik: %d Objekte tragen \"LOD\" "
                            "im Namen, %d davon erkennt sie (%d Gruppen)\n",
                    with_lod, matched, n_groups);
    }

    /* Second pass: hide objects below max level for their group. */
    int hidden = 0;
    for (int i = start; i < end; i++) {
        GameObject *obj = mgr->slots[i];
        if (!obj || !(obj->flags & OBJ_FLAG_ACTIVE)) continue;

        char base[64] = {0};
        int level = lod_level_from_name(obj->name, base, sizeof(base));
        if (level < 0) continue;

        for (int j = 0; j < n_groups; j++) {
            if (strcasecmp(groups[j].base, base) == 0) {
                if (level < groups[j].max_level) {
                    obj->flags &= ~OBJ_FLAG_VISIBLE;
                    hidden++;
                }
                break;
            }
        }
    }

    free(groups);
    if (hidden > 0)
        fprintf(stderr, "[asw] LOD cull: hid %d lower-detail objects (kept highest per group)\n", hidden);
}

/* Die Bodendreiecke des gerade geladenen Levels. Auf der DC stehen sie
 * genauso in Globals (`*0x8c2402ec` mit der Anzahl in `0x8c2402e8`), und
 * `FUN_8c0bc3c0` setzt danach das Tor `*0x8c2402d4 = 1`, das die
 * Bodenabfrage prueft, bevor sie ueberhaupt sucht. */
static GbspGroundTri *g_ground_tris;
static int            g_ground_count;
/* (1271) The GBSP tree itself, kept for the DC's own ground descent
 * (FUN_8c077d9c 0x8c077e18..0x8c077e94): 24-byte runtime nodes at
 * *0x8c2402dc, plane in XZ (d = p0*x + p1*z + p2), d < 0 -> +0x16 (right),
 * else +0x14 (left); a leaf (+0xc != -1) lists ground-triangle indices. */
typedef struct { float p[3]; uint16_t left, right; int leaf, start, count; } GbspNode;
static GbspNode *g_gbsp_nodes;
static unsigned g_gbsp_version;     /* (1896) +1 with every tree: the next one may lie at the same address */
static int       g_gbsp_node_count;
static uint16_t *g_gbsp_refs;
static int       g_gbsp_ref_count;

/* Das gemeinsame Objektregister, siehe AswRegEntry in asw_loader.h. */
static int g_gap_calls, g_gap_bad, g_gap_lost_objs;
static AswLodoRef  *g_lodo;
static int          g_lodo_count, g_lodo_cap;
static AswLodmEntry *g_lodm;
static int           g_lodm_count, g_lodm_cap;

int asw_lodm_count(void) { return g_lodm_count; }
const AswLodmEntry *asw_lodm_entry(int i)
{
    return (i >= 0 && i < g_lodm_count) ? &g_lodm[i] : NULL;
}

static void asw_lodm_add(int owner_reg, int count, const uint8_t *src, int avail)
{
    if (g_lodm_count == g_lodm_cap) {
        int cap = g_lodm_cap ? g_lodm_cap * 2 : 128;
        AswLodmEntry *n = (AswLodmEntry *)realloc(g_lodm, (size_t)cap * sizeof(*n));
        if (!n) return;
        g_lodm = n; g_lodm_cap = cap;
    }
    AswLodmEntry *e = &g_lodm[g_lodm_count++];
    memset(e, 0, sizeof(*e));
    e->owner_reg = owner_reg;
    e->owner_obj = -1;
    e->count = count;
    int st = count;
    if (st > ASW_MAX_LOD_TIERS) st = ASW_MAX_LOD_TIERS;
    if (st > avail) st = avail;
    for (int i = 0; i < st; i++) memcpy(&e->dist[i], src + i * 4, 4);
    e->stored = st;
}

int asw_lodo_count(void) { return g_lodo_count; }
const AswLodoRef *asw_lodo_entry(int i)
{
    return (i >= 0 && i < g_lodo_count) ? &g_lodo[i] : NULL;
}

static void asw_lodo_add(int owner_reg, int ref_reg, int level)
{
    if (g_lodo_count == g_lodo_cap) {
        int cap = g_lodo_cap ? g_lodo_cap * 2 : 128;
        AswLodoRef *n = (AswLodoRef *)realloc(g_lodo, (size_t)cap * sizeof(*n));
        if (!n) return;
        g_lodo = n; g_lodo_cap = cap;
    }
    AswLodoRef *r = &g_lodo[g_lodo_count++];
    r->owner_reg = owner_reg; r->ref_reg = ref_reg; r->level = level;
    r->owner_obj = r->ref_obj = -1;
}

static int asw_matr_t_on(void)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_MATR_T"); on = !(e && e[0] == '0'); }
    return on;
}
/* (1630) An object's world_matrix in the v x M form the bone/node code uses
 * (w = x*m[0] + y*m[4] + z*m[8] + m[3]).  Since (1619) world_matrix holds
 * the MATR transposed for the renderer (rows: w = m[0]x + m[1]y + m[2]z),
 * so readers in v x M form must transpose it back -- the ground triangles
 * and the particle owner still read it as before (1619) and turned rotated
 * placements the other way.  HH_WM_ROWVEC=0 = old (plain copy). */
void asw_wm_rowvec(const float wm[12], float out[12])
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_WM_ROWVEC"); on = !(e && e[0] == '0'); }
    memcpy(out, wm, sizeof(float) * 12);
    if (!on || !asw_matr_t_on()) return;
    out[1] = wm[4]; out[4] = wm[1];
    out[2] = wm[8]; out[8] = wm[2];
    out[6] = wm[9]; out[9] = wm[6];
}
static void asw_matr_fix(float *m)   /* (1619) Probe: Drehteil transponieren */
{
    if (!asw_matr_t_on()) return;
    float t;
    t = m[1]; m[1] = m[4]; m[4] = t;
    t = m[2]; m[2] = m[8]; m[8] = t;
    t = m[6]; m[6] = m[9]; m[9] = t;
}
static int g_inob_ref_obj[8192], g_inob_ref_val[8192], g_inob_ref_n;   /* (1619) INOB u16 je Objekt */
static AswRegEntry *g_registry;
static int          g_registry_count, g_registry_cap;
static int          g_reg_objs, g_reg_lgts;

static void asw_registry_add(AswRegKind kind, int file_off)
{
    if (g_registry_count == g_registry_cap) {
        int cap = g_registry_cap ? g_registry_cap * 2 : 256;
        AswRegEntry *n = (AswRegEntry *)realloc(g_registry, (size_t)cap * sizeof(*n));
        if (!n) return;                 /* still weiterzaehlen waere schlimmer */
        g_registry = n; g_registry_cap = cap;
    }
    AswRegEntry *e = &g_registry[g_registry_count++];
    e->kind = (uint8_t)kind;
    e->obj_index = -1;
    e->ordinal = (kind == ASW_REG_LGTS) ? g_reg_lgts++ : g_reg_objs++;
    e->file_off = file_off;
}

/* (398) Eine COLA-Zeile auf alle passenden Objekte anwenden.
 *
 * ROM: `FUN_8c11483e(unbenutzt, wert)` laeuft ueber dieselbe globale
 * Objektliste (`_DAT_8c2d3030`, in diesem Port `objman_get_global()`) und ruft
 * je Objekt mit gesetztem COLA-Satz `FUN_8c1147f0(obj+0x2c, cola, wert-10)`:
 *
 *     for (i = 0; i < cola->A; i++)
 *         ziel[i] = zeilen[(stufe + 1) * A + i];
 *
 * `obj+0x2c` ist das LIVE-Farbfeld des Objekts, `obj+0x20` seine Laenge, und
 * die ist gleich `A` -- deshalb passt die Zeile ohne Umrechnung. `group < 0`
 * bildet `FUN_8c11483e` ab (kein Id-Filter); der Id-Filter aus
 * `FUN_8c1146e6`/`FUN_8c114b42` gehoert zu Funktionen, die NICHT kopieren,
 * und ist hier bewusst nur vorgesehen, nicht benutzt.
 *
 * Gibt die Zahl der veraenderten Objekte zurueck. */
/* (399) API[407] -- Helligkeitsversatz auf allen Vertexfarben.
 *
 * ROM: `FUN_8c113514(delta)` laeuft ueber dieselbe Objektliste wie der
 * COLA-Rundruf (`_DAT_8c2d3030`, Modusbyte 0), und je Objekt ueber dessen
 * Farbfeld `obj+0x2c` der Laenge `obj+0x20`:
 *
 *     r += delta; g += delta; b += delta;   je auf [0,255] geklemmt
 *
 * Alpha bleibt unberuehrt -- es wird ausgepackt und unveraendert wieder
 * eingepackt. Aus der Zerlegung von 0x8c113514 abgelesen, nicht aus dem
 * Ghidra-C: dessen `CONCAT44`-Ketten sind hier reines FPSCR-Rauschen (der
 * bekannte Fall aus (364)). Im Maschinencode stehen genau drei echte
 * `fadd fr3,fr2` und vier Klemmpaare gegen 0.0 und 255.0 (0x8c1136d8).
 *
 * Gibt die Zahl der veraenderten Objekte zurueck. */
/* (413) API[406] -- Kontrast/Saettigung um den Grauwert, Parameter in Prozent.
 *
 * ROM: `FUN_8c113154`, dieselbe Objektliste und dasselbe Farbfeld wie
 * API[407]. Je Kanal, mit `m = (r+g+b)/3`:
 *
 *     p > 0:  x > m ?  x + (255 - x) * p / 100        vom Mittel WEG
 *                   :  x -        x  * p / 100
 *     p <= 0: x > m ?  x + (x - m)   * p / 100        zum Mittel HIN
 *                   :  x - (m - x)   * p / 100
 *
 * Aus der Zerlegung abgelesen (0x8c113288 fuer die obere, 0x8c11337e fuer
 * die untere Haelfte), nicht geraten: (412) hatte drei Vermutungen
 * -- Saettigung um den Grauwert, dieselbe mit Extremwerten, voller
 * HSV-Umlauf -- an den Befehlszahlen widerlegt. Diese hier, je Kanal
 * ausgeschrieben uebersetzt, trifft `fdiv` 13 und `fmul` 12 **exakt**
 * (tools/sh4_compile.py). `fadd`/`fsub` weichen ab, weil der ROM
 * `fneg` + `fadd 255.0` benutzt, wo GCC ein `fsub` erzeugt.
 *
 * Zusammen mit API[407] (Helligkeitsversatz) ist das ein Paar:
 * Kontrast und Helligkeit auf denselben Vertexfarben.
 *
 * Gibt die Zahl der veraenderten Objekte zurueck. */
static float asw_contrast_channel(float x, float m, float p)
{
    if (p > 0.0f)
        return (x > m) ? x + (255.0f - x) * p / 100.0f
                       : x -          x   * p / 100.0f;
    return (x > m) ? x + (x - m) * p / 100.0f
                   : x - (m - x) * p / 100.0f;
}

int asw_saturate_vertex_colors(float percent)
{
    ObjectManager *mgr = objman_get_global();
    if (!mgr) return 0;
    int touched = 0;
    for (int i = 0; i < mgr->count; i++) {
        GameObject *o = objman_get(mgr, i);
        if (!o || !o->aob_model) continue;
        AOBModel *m = o->aob_model;
        if (!m->argb_slots || m->argb_slot_count <= 0) continue;
        for (int k = 0; k < m->argb_slot_count; k++) {
            int vi = m->argb_slots[k];
            if (vi < 0 || vi >= AOB_MAX_VERTICES) continue;
            uint32_t c = m->vert_argb[vi];
            float ch[3] = {
                (float)((c >> 16) & 0xff),
                (float)((c >>  8) & 0xff),
                (float)( c        & 0xff),
            };
            float mean = (ch[0] + ch[1] + ch[2]) / 3.0f;
            for (int q = 0; q < 3; q++) {
                ch[q] = asw_contrast_channel(ch[q], mean, percent);
                if (ch[q] < 0.0f)   ch[q] = 0.0f;
                if (ch[q] > 255.0f) ch[q] = 255.0f;
            }
            m->vert_argb[vi] = (c & 0xff000000u)
                             | ((uint32_t)ch[0] << 16)
                             | ((uint32_t)ch[1] <<  8)
                             |  (uint32_t)ch[2];
            if (k < m->argb_count) m->argb_table[k] = m->vert_argb[vi];   /* (1169) */
        }
        touched++;
    }
    return touched;
}

int asw_shift_vertex_colors(float delta)
{
    ObjectManager *mgr = objman_get_global();
    if (!mgr) return 0;
    int touched = 0;
    for (int i = 0; i < mgr->count; i++) {
        GameObject *o = objman_get(mgr, i);
        if (!o || !o->aob_model) continue;
        AOBModel *m = o->aob_model;
        if (!m->argb_slots || m->argb_slot_count <= 0) continue;
        for (int k = 0; k < m->argb_slot_count; k++) {
            int vi = m->argb_slots[k];
            if (vi < 0 || vi >= AOB_MAX_VERTICES) continue;
            uint32_t c = m->vert_argb[vi];
            float ch[3] = {
                (float)((c >> 16) & 0xff),
                (float)((c >>  8) & 0xff),
                (float)( c        & 0xff),
            };
            for (int q = 0; q < 3; q++) {
                ch[q] += delta;
                if (ch[q] < 0.0f)   ch[q] = 0.0f;
                if (ch[q] > 255.0f) ch[q] = 255.0f;
            }
            m->vert_argb[vi] = (c & 0xff000000u)
                             | ((uint32_t)ch[0] << 16)
                             | ((uint32_t)ch[1] <<  8)
                             |  (uint32_t)ch[2];
            if (k < m->argb_count) m->argb_table[k] = m->vert_argb[vi];   /* (1169) */
        }
        touched++;
    }
    return touched;
}

int asw_apply_color_state(int group, int level)
{
    ObjectManager *mgr = objman_get_global();
    if (!mgr) return 0;
    int touched = 0;
    for (int i = 0; i < mgr->count; i++) {
        GameObject *o = objman_get(mgr, i);
        if (!o || !o->aob_model) continue;
        AOBModel *m = o->aob_model;
        if (!m->cola_rows || !m->argb_slots || m->cola_width <= 0) continue;
        if (group >= 0 && m->cola_group != group) continue;
        int row = level + 1;
        if (row < 0) row = 0;
        if (row >= m->cola_states) row = m->cola_states - 1;
        const uint32_t *src = m->cola_rows + (size_t)row * (size_t)m->cola_width;
        for (int k = 0; k < m->cola_width; k++) {
            int vi = m->argb_slots[k];
            if (vi >= 0 && vi < AOB_MAX_VERTICES)
                m->vert_argb[vi] = src[k];
            if (k < m->argb_count) m->argb_table[k] = src[k];   /* (1169) */
        }
        m->cola_level = level;
        touched++;
    }
    return touched;
}

/* (1357) COLA ueber die ZEIT -- FUN_8c113f14, aus den Statikobjekt-
 * zeichnern FUN_8c0c3fa4/FUN_8c0c503c/FUN_8c0c57ec je Bild gerufen
 * (0x8c113f14..0x8c114600 roh gelesen):
 *
 *   t = jetzt - start
 *   gebunden (+0xd0) und Ausloeser 0x8c2e31cc[id] aus     -> nichts
 *   Endzeit gesetzt und vorbei: gebunden = 1, Ausloeser aus -> nichts
 *   keine Schleife und t > P (Pingpong: 2P)               -> nichts (steht)
 *   rem = t mod P (Pingpong 2P), 0 -> P
 *   vorwaerts, Zustand k = 0, 1, ...:
 *       rem <= Uebergang[k]: Mischung von Zustand k-1 (bei k = 0 ohne
 *            Pingpong: n-1) nach k, Gewicht rem / Uebergang[k]
 *       sonst rem -= Uebergang[k]; rem <= Halt[k]: Zustand k steht
 *       sonst rem -= Halt[k]
 *   Pingpong, zweite Haelfte (rem >= P): rueckwaerts ab n-1, erst die
 *       Haltezeit, dann der Uebergang zu k-1.
 *   Schreiben: steht Zustand k (oder Flag[k] == 0) und ist k schon die
 *       letzte Zeile (+0xf0), nichts; sonst Zeile k+1 kopieren, +0xf0 = k.
 *       Mischen: je Kanal A/R/G/B w_k * Zeile(k+1) + w_alt * Zeile(alt+1),
 *       abgeschnitten (ftrc).  Die Mischung setzt +0xf0 NICHT.
 *
 * Uhr: DAT_8c14a218, ein Spielbild (30/s) -- dieselbe wie bei TEXA.
 * Beim Laden (FUN_8c114a14): Start = jetzt, +0xf0 = -1, Pingpong ->
 * Uebergang[0] = 0, P = Summe(Uebergang + Halt); ungebunden -> Ausloeser
 * an.  Kopfwort 8 != 0 -> FUN_8c114954(satz, wort - 9).
 * Der Port stempelt beim ersten Auswerten statt beim Laden -- dieselbe
 * Uhrdifferenz, nur ohne die Ladezeit.  HH_COLA_ANIM=0 = alt (steht). */
static int cola_anim_on(void)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_COLA_ANIM"); on = !(e && e[0] == '0'); }
    return on;
}

static void cola_write(AOBModel *m, const AobCola *c, const uint32_t *src)
{
    if (c->sink) { memcpy(c->sink, src, sizeof(uint32_t) * (size_t)c->width); return; }   /* (1701) */
    if (c->nd < 0) {
        for (int k = 0; k < c->width; k++) {
            int vi = (m->argb_slots && k < m->argb_slot_count) ? m->argb_slots[k] : -1;
            if (vi >= 0 && vi < AOB_MAX_VERTICES) m->vert_argb[vi] = src[k];
            if (k < m->argb_count) m->argb_table[k] = src[k];
        }
        return;
    }
    /* (1358) AOB: das Farbfeld des Unterobjekts */
    if (c->nd > AOB_MAX_BONES) return;
    int base = m->node_argb_base[c->nd], cnt = m->node_argb_count[c->nd];
    for (int k = 0; k < c->width && k < cnt; k++)
        if (base + k < m->argb_count) m->argb_table[base + k] = src[k];
}

/* FUN_8c114954(satz, stufe) -- auch der Rundruf FUN_8c114b42 (API[423]/[424]) */
static void cola_phase(AobCola *c, int phase, int32_t now)
{
    c->cur = (int)(int8_t)phase;
    c->start = now;
    for (int i = 0; i < phase && i < c->n; i++)
        c->start -= (int32_t)c->trans[i] + (int32_t)c->dwell[i];
    c->end = c->start + c->period;
    if (c->pp) c->end += c->period;
    if (c->loop) c->end = 0;
}

static void cola_arm(AobCola *c, int32_t now)
{
    c->armed = 1;
    c->start = now;                              /* FUN_8c114a14 */
    c->cur = -1;
    c->end = 0;
    if (!c->gated) asb_trigger_enable(c->group, 1);
    if (c->pp) c->trans[0] = 0;
    c->period = 0;
    for (int i = 0; i < c->n; i++)
        c->period += (int32_t)c->trans[i] + (int32_t)c->dwell[i];
    if (c->frame) cola_phase(c, c->frame - 9, now);
}

static void cola_eval(AOBModel *m, AobCola *c, int32_t now)
{
    const uint32_t *rows = c->nd < 0 ? m->cola_rows : c->rows;
    if (!rows || c->width <= 0) return;
    if (!c->armed) cola_arm(c, now);
    int32_t t = now - c->start;
    if (c->gated && !asb_trigger_is_active(c->group)) return;
    if (c->end && c->end < now) {
        c->gated = 1; asb_trigger_enable(c->group, 0); return;
    }
    int32_t P = c->period, n = c->n;
    if (!c->loop && (c->pp ? t > 2 * P : t > P)) return;
    if (P <= 0 || n <= 0 || t < 0) return;
    int hold = 0, from = 0, to = 0;
    float wto = 0.0f, wfrom = 0.0f;
    int32_t rem;
    int back = 0;
    if (c->pp) {
        rem = t % (2 * P); if (rem == 0) rem = 2 * P;
        back = rem >= P;
    } else {
        rem = t % P; if (rem == 0) rem = P;
    }
    if (back) {
        rem -= P; to = n - 1;
        for (;;) {
            if (to < 0) { to = 0; hold = 1; break; }            /* Port-Schutz */
            if ((int32_t)c->dwell[to] >= rem) { hold = 1; break; }
            rem -= c->dwell[to];
            int32_t tr = c->trans[to];
            if (tr >= rem) {
                wto = (float)(tr - rem) / (float)tr; wfrom = (float)rem / (float)tr;
                from = to - 1; break;
            }
            rem -= tr; to--;
        }
    } else {
        for (;;) {
            if (to >= n) { to = n - 1; hold = 1; break; }       /* Port-Schutz */
            int32_t tr = c->trans[to];
            if (tr >= rem) {
                wfrom = (float)(tr - rem) / (float)tr; wto = (float)rem / (float)tr;
                from = to - 1;
                if (from < 0 && !c->pp) from = n - 1;
                break;
            }
            rem -= tr;
            if ((int32_t)c->dwell[to] >= rem) { hold = 1; break; }
            rem -= c->dwell[to]; to++;
        }
    }
    if ((int)(int8_t)c->cur == to && hold) return;
    int A = c->width;
    if (to + 1 >= c->states || from + 1 >= c->states) return;
    const uint32_t *rt = rows + (size_t)(to + 1) * (size_t)A;
    if (hold || !c->flag[to]) {
        if ((int)(int8_t)c->cur == to) return;
        cola_write(m, c, rt);
        c->cur = to;
        return;
    }
    const uint32_t *rf = rows + (size_t)(from + 1) * (size_t)A;
    uint32_t stackbuf[256], *tmp = A <= 256 ? stackbuf : (uint32_t *)malloc(sizeof(uint32_t) * (size_t)A);
    if (!tmp) return;
    for (int i = 0; i < A; i++) {
        uint32_t a = rt[i], b = rf[i], o = 0;
        for (int sh = 24; sh >= 0; sh -= 8) {
            float v = wto * (float)((a >> sh) & 0xff) + wfrom * (float)((b >> sh) & 0xff);
            o |= ((uint32_t)(int)v & 0xffu) << sh;
        }
        tmp[i] = o;
    }
    cola_write(m, c, tmp);
    if (tmp != stackbuf) free(tmp);
}

void asw_cola_arm_now(AobCola *c) { if (c && !c->armed) cola_arm(c, (int32_t)aob_game_clock()); }

void asw_cola_eval_sink(AobCola *c)
{
    if (c && c->sink && c->rows && c->nd >= 0 && cola_anim_on()) cola_eval(NULL, c, (int32_t)aob_game_clock());
}

/* (1903) a model drawn without a GameObject (the pause menu's) */
void asw_cola_model_tick(void *aob_model)
{
    AOBModel *m = (AOBModel *)aob_model;
    if (!m || !cola_anim_on()) return;
    for (int k = 0; k < m->cola_count; k++)
        if (m->colas[k].nd >= 0) cola_eval(m, &m->colas[k], (int32_t)aob_game_clock());
}

/* (1358) Ein AOB-Modell kann von mehreren Objekten geteilt werden; die
 * Bank liegt im Modell wie auf der DC (am Unterobjekt des geladenen
 * Modells) -- je Bild genuegt EIN Durchgang. */
int asw_cola_tick(void)
{
    if (!cola_anim_on()) return 0;
    ObjectManager *mgr = objman_get_global();
    if (!mgr) return 0;
    int32_t now = (int32_t)aob_game_clock();
    static uint32_t stamp = 1;
    stamp++;
    int n = 0, na = 0;
    for (int i = 0; i < mgr->count; i++) {
        GameObject *o = objman_get(mgr, i);
        if (!o || !o->aob_model) continue;
        AOBModel *m = o->aob_model;
        if (m->cola_count <= 0) continue;
        if (m->cola_tick_stamp == stamp) continue;
        m->cola_tick_stamp = stamp;
        for (int k = 0; k < m->cola_count; k++) {
            cola_eval(m, &m->colas[k], now);
            n++; if (m->colas[k].nd >= 0) na++;
        }
        if (m->cola_count && m->colas[0].nd >= 0 && getenv("HH_COLA_TRACE") && strcmp(o->name, "MapTargetPrimary") == 0) {
            static int fr = 0;
            const AobCola *c = &m->colas[0];
            if (c->nd <= AOB_MAX_BONES && (++fr % 5) == 0 && fr <= 60)
                fprintf(stderr, "[cola] MapTargetPrimary Takt %d: Farbe %08x\n", (int)now, m->argb_table[m->node_argb_base[c->nd]]);
        }
        if (m->cola_count && m->colas[0].nd >= 0 && getenv("HH_COLA_TRACE") && !m->cola_said) {
            m->cola_said = 1;
            const AobCola *c = &m->colas[0];
            fprintf(stderr, "[cola] Objekt %d '%s' bei (%.0f, %.0f, %.0f): %d Baenke, erste: Knoten %d, %d Farben, %d Zustaende, Schleife %d, gebunden %d, Id %d\n",
                    i, o->name, o->pos[0], o->pos[1], o->pos[2], m->cola_count, c->nd, c->width, c->n, c->loop, c->gated, c->group);
        }
    }
    static int last = -1, said = 0;
    if (n != last && said < 8 && getenv("HH_COLA_TRACE")) {
        said++; last = n;
        fprintf(stderr, "[cola] %d Farbbaenke mit Zeitsteuerung im Takt (%d davon in .AOB-Unterobjekten)\n", n, na);
    }
    return n;
}

/* (1357) FUN_8c114b42(id, wert): jede Bank mit Ausloeser-Id `id` springt
 * auf Stufe wert - 10 (FUN_8c114954).  Erster Lauf: Objektliste
 * _DAT_8c2d3030 (Satz an obj+0x4c, die ASW-Baenke); zweiter Lauf (1358):
 * Bereichsobjekte _DAT_8c270df8 Typ 3, je Unterobjekt +0x98 -- die
 * Baenke der geladenen Modelle. */
int asw_cola_broadcast(int id, int value)
{
    if (!cola_anim_on()) return 0;
    ObjectManager *mgr = objman_get_global();
    if (!mgr) return 0;
    int32_t now = (int32_t)aob_game_clock();
    static uint32_t stamp = 1;
    stamp++;
    int n = 0;
    for (int i = 0; i < mgr->count; i++) {
        GameObject *o = objman_get(mgr, i);
        if (!o || !o->aob_model) continue;
        AOBModel *m = o->aob_model;
        if (m->cola_bcast_stamp == stamp) continue;
        m->cola_bcast_stamp = stamp;
        for (int k = 0; k < m->cola_count; k++) {
            AobCola *c = &m->colas[k];
            if (c->group != id) continue;
            if (!c->armed) cola_arm(c, now);
            cola_phase(c, value - 10, now);
            n++;
        }
    }
    return n;
}

/* (1750) FUN_8c114c7c(id): a ping-pong bank still on its way up runs back
 * the way it came, and its channel goes off when it is down.  The ROM walks
 * only the level's own objects (type 0 of _DAT_8c2d3030, +0x4c). */
int asw_cola_reverse(int id)
{
    ObjectManager *mgr = objman_get_global();
    if (!cola_anim_on() || !mgr) return 0;
    int32_t now = (int32_t)aob_game_clock();
    int n = 0;
    for (int i = 0; i < mgr->count; i++) {
        GameObject *o = objman_get(mgr, i);
        if (!o || !o->aob_model) continue;
        for (int k = 0; k < o->aob_model->cola_count; k++) {
            AobCola *c = &o->aob_model->colas[k];
            if (c->nd >= 0 || c->group != id || !c->armed || c->pp != 1) continue;
            int32_t t = now - c->start;
            if (t >= c->period) continue;
            c->start = now - 2 * c->period + t;
            c->end = now + t;
            n++;
        }
    }
    return n;
}

/* (1722) FUN_8c1146e6(id, from, to) -> FUN_8c114608: start the bank at state
 * `from`, end it after state `to` - 1; (0, 0) = FUN_8c114954(bank, 0). */
int asw_cola_play(int id, int from, int to)
{
    ObjectManager *mgr = objman_get_global();
    if (!cola_anim_on() || !mgr) return 0;
    int32_t now = (int32_t)aob_game_clock();
    int n = 0;
    static uint32_t stamp = 0x40000000u;                 /* apart from asw_cola_broadcast's */
    stamp++;
    asb_trigger_enable(id, 1);                           /* 0x8c2e31cc[id] = 1 */
    for (int i = 0; i < mgr->count; i++) {
        GameObject *o = objman_get(mgr, i);
        if (!o || !o->aob_model) continue;
        AOBModel *m = o->aob_model;
        if (m->cola_bcast_stamp == stamp) continue;
        m->cola_bcast_stamp = stamp;
        for (int k = 0; k < m->cola_count; k++) {
            AobCola *c = &m->colas[k];
            if (c->group != id) continue;
            if (!c->armed) cola_arm(c, now);
            if (from == 0 && to == 0) { cola_phase(c, 0, now); n++; continue; }
            if (from >= to) continue;
            c->start = now; c->cur = (int)(int8_t)from;
            for (int q = 0; q < from && q < c->n; q++) c->start -= (int32_t)c->trans[q] + (int32_t)c->dwell[q];
            c->end = c->start;
            for (int q = 0; q < to && q < c->n; q++) c->end += (int32_t)c->trans[q] + (int32_t)c->dwell[q];
            n++;
        }
    }
    return n;
}

int asw_registry_count(void) { return g_registry_count; }

const AswRegEntry *asw_registry_entry(int i)
{
    if (i < 0 || i >= g_registry_count) return NULL;
    return &g_registry[i];
}

static AswTlGroup s_tl[3];
static int        s_tl_have[3];
const AswTlGroup *asw_tl_group(int g) { return (g >= 0 && g < 3 && s_tl_have[g]) ? &s_tl[g] : NULL; }
void asw_tl_reset(void) { memset(s_tl, 0, sizeof s_tl); memset(s_tl_have, 0, sizeof s_tl_have); }

void asw_registry_reset(void)
{
    free(g_registry);
    g_registry = NULL;
    g_registry_count = g_registry_cap = 0;
    g_reg_objs = g_reg_lgts = 0;
}

int asw_ground_tri_count(void) { return g_ground_count; }

const GbspGroundTri *asw_ground_tri(int i)
{
    if (i < 0 || i >= g_ground_count) return NULL;
    return &g_ground_tris[i];
}

void asw_ground_tris_reset(void)
{
    free(g_ground_tris);
    g_ground_tris = NULL;
    free(g_gbsp_nodes); g_gbsp_nodes = NULL; g_gbsp_node_count = 0; g_gbsp_version++;
    free(g_gbsp_refs);  g_gbsp_refs = NULL;  g_gbsp_ref_count = 0;
    g_ground_count = 0;
}

/* (695) The first consumer of the ground list -- FUN_8c077d9c's port.
 * A ground triangle names its OBJS object through the registry and three
 * of that object's POIN vertices; the vertices are brought into the world
 * the way the object is drawn (its world matrix, else its position) and
 * the point is tested against the triangle's XZ footprint.  Of the
 * triangles under (x, z) the highest one at or below y_from + 50 wins;
 * with none there, the lowest one above it. */
static int ground_tri_world(const GbspGroundTri *t, float w[3][3])
{
    const AswRegEntry *e = asw_registry_entry(t->obj_index);
    if (!e || e->obj_index < 0) return 0;
    const GameObject *o = objman_get(objman_get_global(), e->obj_index);
    if (!o || !o->aob_model) return 0;
    const AOBModel *m = o->aob_model;
    for (int k = 0; k < 3; k++) {
        if (t->v[k] >= m->vertex_count) return 0;
        const AOBVertex *v = &m->vertices[t->v[k]];
        if (o->flags & OBJ_FLAG_USE_WORLD_MATRIX) {
            float M[12]; asw_wm_rowvec(o->world_matrix, M);   /* (1630) */
            w[k][0] = v->x * M[0] + v->y * M[4] + v->z * M[8]  + M[3];
            w[k][1] = v->x * M[1] + v->y * M[5] + v->z * M[9]  + M[7];
            w[k][2] = v->x * M[2] + v->y * M[6] + v->z * M[10] + M[11];
        } else {
            w[k][0] = v->x + o->pos[0];
            w[k][1] = v->y + o->pos[1];
            w[k][2] = v->z + o->pos[2];
        }
    }
    return 1;
}

int asw_ground_probe(float x, float y_from, float z, float *out_y, int *out_surface)
{
    return asw_ground_probe_normal(x, y_from, z, out_y, out_surface, NULL);
}

/* (1067) The same probe, also handing out the chosen triangle's normal
 * (upward, unit): FUN_8c077d9c keeps it in 0x8c2402f0 (memcpy at
 * 0x8c0783c2/0x8c078a2e, beside the material at 0x8c240300), and the hero
 * reads it back through FUN_8c079230 for the stair clips (hero_stairs.c). */
static int g_gp_hulls;          /* (1388) the walk probe also takes object hulls */
static int g_gp_hull_obj = -1;  /* (1388) object of the last hull candidate taken */
static int ground_probe_core(float x, float y_from, float z, float *out_y, int *out_surface,
                             float out_normal[3], const uint16_t *list, int list_n);
/* (1306) the bike wheel's ground (FUN_8c0f9058) on the port's GBSP tree */
#include "bike_profile.h"
static BpNode *g_bp_nodes; static int g_bp_count; static unsigned g_bp_version;
static int bp_tri(int tri, float v[3][3], int *surface, void *ctx)
{
    (void)ctx;
    if (tri < 0 || tri >= g_ground_count) return 0;
    if (!ground_tri_world(&g_ground_tris[tri], v)) return 0;
    *surface = g_ground_tris[tri].surface;
    return 1;
}
int asw_gbsp_loaded(void) { return g_gbsp_nodes && g_gbsp_node_count > 0 && g_gbsp_refs; }
static int bp_nodes_ready(void)
{
    if (!g_gbsp_nodes || g_gbsp_node_count <= 0 || !g_gbsp_refs) return 0;
    if (!g_bp_nodes || g_bp_version != g_gbsp_version || g_bp_count != g_gbsp_node_count) {
        free(g_bp_nodes);
        g_bp_nodes = calloc((size_t)g_gbsp_node_count, sizeof(BpNode));
        if (!g_bp_nodes) return 0;
        for (int i = 0; i < g_gbsp_node_count; i++) {
            const GbspNode *n = &g_gbsp_nodes[i]; BpNode *b = &g_bp_nodes[i];
            memcpy(b->p, n->p, sizeof b->p);
            b->left = n->left; b->right = n->right;
            b->count = n->leaf ? n->count : -1;
            b->tris = n->leaf ? g_gbsp_refs + n->start : NULL;
        }
        g_bp_version = g_gbsp_version; g_bp_count = g_gbsp_node_count;
    }
    return 1;
}
/* (2080) FUN_8c07a23c(*0x8c2402dc, o, a, b, rec): the segment a-b against the
 * ground triangles, the third source of the collision query's MODE 3.  In a
 * leaf every triangle, from both sides (FUN_8c097ffc, measured), the one
 * nearest to o; at a node the plane in XZ (FUN_8c077b3c): both ends on one
 * side -> that child, else split there and the child of a first. */
static int ground_seg_tri(const float w[3][3], const float a[3], const float b[3], float *t, float n[3])
{
    float e1[3], e2[3], d[3], q[3], r[3], s[3];
    for (int k = 0; k < 3; k++) { e1[k] = w[1][k] - w[0][k]; e2[k] = w[2][k] - w[0][k]; d[k] = b[k] - a[k]; s[k] = a[k] - w[0][k]; }
    q[0] = d[1]*e2[2] - d[2]*e2[1]; q[1] = d[2]*e2[0] - d[0]*e2[2]; q[2] = d[0]*e2[1] - d[1]*e2[0];
    float det = e1[0]*q[0] + e1[1]*q[1] + e1[2]*q[2];
    if (fabsf(det) < 1e-9f) return 0;
    float u = (s[0]*q[0] + s[1]*q[1] + s[2]*q[2]) / det;
    r[0] = s[1]*e1[2] - s[2]*e1[1]; r[1] = s[2]*e1[0] - s[0]*e1[2]; r[2] = s[0]*e1[1] - s[1]*e1[0];
    float v = (d[0]*r[0] + d[1]*r[1] + d[2]*r[2]) / det;
    if (u < -1e-4f || v < -1e-4f || u + v > 1.0001f) return 0;
    *t = (e2[0]*r[0] + e2[1]*r[1] + e2[2]*r[2]) / det;
    if (*t < 0.0f || *t > 1.0f) return 0;
    n[0] = e1[1]*e2[2] - e1[2]*e2[1]; n[1] = e1[2]*e2[0] - e1[0]*e2[2]; n[2] = e1[0]*e2[1] - e1[1]*e2[0];
    float l = sqrtf(n[0]*n[0] + n[1]*n[1] + n[2]*n[2]);
    if (l <= 0.0f) return 0;
    for (int k = 0; k < 3; k++) n[k] /= l;
    return 1;
}
static int ground_seg_node(int ni, int depth, const float o[3], const float a[3], const float b[3],
                           float pt[3], float nr[3], int *surface)
{
    if (ni < 0 || ni >= g_gbsp_node_count || depth > 200) return 0;
    const GbspNode *n = &g_gbsp_nodes[ni];
    if (n->leaf) {
        float best = 0.0f; int found = 0;
        for (int i = 0; i < n->count; i++) {
            int k = g_gbsp_refs[n->start + i];
            float w[3][3], t, m[3], p[3], q = 0.0f;
            if (k >= g_ground_count || !ground_tri_world(&g_ground_tris[k], w) || !ground_seg_tri(w, a, b, &t, m)) continue;
            for (int c = 0; c < 3; c++) { p[c] = a[c] + (b[c] - a[c]) * t; q += (p[c] - o[c]) * (p[c] - o[c]); }
            if (found && q >= best) continue;
            best = q; found = 1;
            memcpy(pt, p, sizeof p); memcpy(nr, m, sizeof m); *surface = g_ground_tris[k].surface;
        }
        return found;
    }
    float da = n->p[0] * a[0] + n->p[1] * a[2] + n->p[2], db = n->p[0] * b[0] + n->p[1] * b[2] + n->p[2];
    int ca = da < 0.0f ? n->right : n->left, cb = db < 0.0f ? n->right : n->left;
    if (ca == cb) return ground_seg_node(ca, depth + 1, o, a, b, pt, nr, surface);
    float s = da / (da - db), m[3];
    for (int c = 0; c < 3; c++) m[c] = a[c] + (b[c] - a[c]) * s;
    return ground_seg_node(ca, depth + 1, o, a, m, pt, nr, surface)
        || ground_seg_node(cb, depth + 1, o, m, b, pt, nr, surface);
}
int asw_ground_segment(const float a[3], const float b[3], float point[3], float normal[3], int *surface)
{
    if (!g_gbsp_nodes || g_gbsp_node_count <= 0 || !g_gbsp_refs) return 0;
    return ground_seg_node(0, 0, a, a, b, point, normal, surface);
}

float asw_wheel_ground(const float axis[3], const float P[3], float r, int *surface)
{
    if (!bp_nodes_ready()) return -9999999.0f;
    BpProfile prof;
    float h = bprof_ground(g_bp_nodes, g_bp_count, bp_tri, NULL, axis, P, r, &prof);
    if (surface) *surface = prof.surface;
    return h;
}
/* (1933) FUN_8c0798b0(A, B) alone: the ground's polyline from A to B; the point count */
int asw_ground_profile(const float A[3], const float B[3], float *s, float *y, int max)
{
    if (!bp_nodes_ready()) return 0;
    static BpProfile prof;
    int n = bprof_build(g_bp_nodes, g_bp_count, bp_tri, NULL, A, B, &prof);
    if (n > prof.n) n = prof.n;
    if (n > max) n = max;
    for (int i = 0; i < n; i++) { s[i] = prof.s[i]; y[i] = prof.y[i]; }
    return n;
}

/* (1306) HH_GVERT_DUMP=<file>: once, on the first ground probe (the objects
 * exist by then), the raw POIN arrays of every registry entry a ground
 * triangle names -- what *0x8c2d3030[i]+0x24 points at on the DC -- for the
 * profile bench (recomp t_prof).  "reg i n count welt flag pos x y z", then
 * one "%08x %08x %08x" line per vertex, in WORLD coordinates (as
 * ground_tri_world sees them). */
static void ground_vert_dump(void)
{
    static int done = 0;
    if (done) return;
    done = 1;
    if (getenv("HH_WM_CENSUS")) {   /* (1630) wo wirkt asw_wm_rowvec? */
        int wm = 0, rot = 0, pem = 0, prot = 0;
        for (int k = 0; k < g_ground_count; k++) {
            const AswRegEntry *e = asw_registry_entry(g_ground_tris[k].obj_index);
            const GameObject *o = (e && e->obj_index >= 0) ? objman_get(objman_get_global(), e->obj_index) : NULL;
            if (!o || !(o->flags & OBJ_FLAG_USE_WORLD_MATRIX)) continue;
            wm++; const float *M = o->world_matrix;
            if (fabsf(M[1] - M[4]) > 1e-3f || fabsf(M[2] - M[8]) > 1e-3f || fabsf(M[6] - M[9]) > 1e-3f) rot++;
        }
        ObjectManager *om = objman_get_global();
        for (int i = 0; om && i < om->count; i++) { const GameObject *o = om->slots[i];
            if (!o || !(o->flags & OBJ_FLAG_USE_WORLD_MATRIX) || !o->aob_model || o->aob_model->emitter_count <= 0) continue;
            pem++; const float *M = o->world_matrix;
            if (fabsf(M[1] - M[4]) > 1e-3f || fabsf(M[2] - M[8]) > 1e-3f || fabsf(M[6] - M[9]) > 1e-3f) { prot++;
                if (prot <= 5) fprintf(stderr, "[wm-census]   Partikelbesitzer '%s' (%d Emitter)\n", o->name, o->aob_model->emitter_count); } }
        fprintf(stderr, "[wm-census] Boden: %d Dreiecke, %d aus Weltmatrix-Objekten, %d davon gedreht | Partikelbesitzer mit Weltmatrix: %d, %d gedreht\n",
                g_ground_count, wm, rot, pem, prot);
    }
    const char *dp = getenv("HH_GVERT_DUMP");
    FILE *df = dp ? fopen(dp, "w") : NULL;
    if (!df) return;
    int maxreg = -1;
    for (int k = 0; k < g_ground_count; k++) if ((int)g_ground_tris[k].obj_index > maxreg) maxreg = g_ground_tris[k].obj_index;
    for (int r = 0; r <= maxreg; r++) {
        const AswRegEntry *e = asw_registry_entry(r);
        const GameObject *o = (e && e->obj_index >= 0) ? objman_get(objman_get_global(), e->obj_index) : NULL;
        const AOBModel *m = o ? o->aob_model : NULL;
        int n = m ? m->vertex_count : 0;
        fprintf(df, "reg %d n %d welt %d pos %g %g %g\n", r, n, o ? ((o->flags & OBJ_FLAG_USE_WORLD_MATRIX) ? 1 : 0) : -1,
                o ? o->pos[0] : 0.0, o ? o->pos[1] : 0.0, o ? o->pos[2] : 0.0);
        for (int k = 0; k < n; k++) {
            /* world, the same transform as ground_tri_world() */
            const AOBVertex *v = &m->vertices[k]; float w[3];
            if (o->flags & OBJ_FLAG_USE_WORLD_MATRIX) {
                float M[12]; asw_wm_rowvec(o->world_matrix, M);   /* (1630) */
                w[0] = v->x * M[0] + v->y * M[4] + v->z * M[8]  + M[3];
                w[1] = v->x * M[1] + v->y * M[5] + v->z * M[9]  + M[7];
                w[2] = v->x * M[2] + v->y * M[6] + v->z * M[10] + M[11];
            } else { w[0] = v->x + o->pos[0]; w[1] = v->y + o->pos[1]; w[2] = v->z + o->pos[2]; }
            uint32_t b[3]; memcpy(&b[0], &w[0], 4); memcpy(&b[1], &w[1], 4); memcpy(&b[2], &w[2], 4);
            fprintf(df, "%08x %08x %08x\n", b[0], b[1], b[2]);
        }
    }
    fclose(df);
    fprintf(stderr, "[asw] HH_GVERT_DUMP: %d Registereintraege nach %s\n", maxreg + 1, dp);
}

static int asw_ground_probe_normal_inner(float x, float y_from, float z, float *out_y, int *out_surface,
                                         float out_normal[3]);
int asw_ground_probe_normal(float x, float y_from, float z, float *out_y, int *out_surface,
                            float out_normal[3])
{
    static int hulls = -1;
    if (hulls < 0) { const char *e = getenv("HH_GROUND_HULLS"); hulls = !(e && e[0] == '0'); }
    g_gp_hulls = hulls; g_gp_hull_obj = -1;
    int r_ = asw_ground_probe_normal_inner(x, y_from, z, out_y, out_surface, out_normal);
    g_gp_hulls = 0;
    {   static int tr = -1; static int last = -2;
        if (tr < 0) { const char *e = getenv("HH_GROUND_HULLS_TRACE"); tr = (e && e[0] == '1'); }
        static int listed = 0;
        if (tr && !listed && kmyGetFrameCount() > 200) {   /* once, after frame 200: every object carrying a walkable (0x8000) hull */
            listed = 1;
            ObjectManager *mgr = objman_get_global();
            for (int oi = 0; mgr && oi < mgr->count; oi++) {
                const GameObject *o = mgr->slots[oi];
                if (!o || !o->aob_model) continue;
                int nh = 0;
                for (int h = 0; h < o->aob_model->hull_count; h++) if (o->aob_model->hulls[h].flags & 0x8000) nh++;
                if (nh) fprintf(stderr, "[ground] begehbare Huellen: Objekt %d '%s' bei (%.0f, %.0f, %.0f), %d Huelle(n), sichtbar %d\n",
                                oi, o->name, o->pos[0], o->pos[1], o->pos[2], nh, (o->flags & OBJ_FLAG_VISIBLE) ? 1 : 0);
            }
        }
        if (tr && g_gp_hull_obj != last) {
            last = g_gp_hull_obj;
            const GameObject *o = g_gp_hull_obj >= 0 ? objman_get(objman_get_global(), g_gp_hull_obj) : NULL;
            fprintf(stderr, "[ground] Huellenkandidat: %s (%.0f, %.0f, %.0f) -> %.1f\n", o ? o->name : "keiner", x, y_from, z, out_y ? *out_y : 0.0f);
        }
    }
    return r_;
}
static int asw_ground_probe_normal_inner(float x, float y_from, float z, float *out_y, int *out_surface,
                                         float out_normal[3])
{
    if (g_ground_count > 0) ground_vert_dump();
    {   /* (1799) HH_GROUND_SURF_LIST=1 (Sonde, einmal): Flaechenarten aller
         * Bodendreiecke mit Anzahl und einem Mittelpunkt je Art */
        static int done = 0;
        if (!done && g_ground_count > 0 && getenv("HH_GROUND_SURF_LIST")) {
            done = 1; int cnt[16] = {0}; float ex[16][3];
            for (int k = 0; k < g_ground_count; k++) {
                float w[3][3]; if (!ground_tri_world(&g_ground_tris[k], w)) continue;
                int sf = g_ground_tris[k].surface & 15;
                if (cnt[sf]++ == 0 || (cnt[sf] % 50) == 0)
                    for (int c = 0; c < 3; c++) ex[sf][c] = (w[0][c] + w[1][c] + w[2][c]) / 3.0f;
                if (sf == 5 && cnt[sf] <= 8)
                    fprintf(stderr, "[ground-surf] Wasser Dreieck %d Mitte (%.0f, %.0f, %.0f)\n", k,
                            (w[0][0]+w[1][0]+w[2][0])/3.0f, (w[0][1]+w[1][1]+w[2][1])/3.0f, (w[0][2]+w[1][2]+w[2][2])/3.0f);
            }
            for (int sf = 0; sf < 16; sf++) if (cnt[sf])
                fprintf(stderr, "[ground-surf] Flaeche %d: %d Dreiecke, z.B. (%.0f, %.0f, %.0f)\n", sf, cnt[sf], ex[sf][0], ex[sf][1], ex[sf][2]);
        }
    }
    {   /* HH_GROUND_SCAN="x:z" (Sonde, einmal): JEDES Bodendreieck, dessen XZ-Fussabdruck
         * den Punkt deckt, mit Hoehe und Objekt -- unabhaengig vom GBSP-Blatt */
        static int done = 0; float sx, sz; const char *e;
        if (!done && g_ground_count > 0 && (e = getenv("HH_GROUND_SCAN")) && sscanf(e, "%f:%f", &sx, &sz) == 2) {
            done = 1; int hits = 0;
            for (int k = 0; k < g_ground_count; k++) {
                float w[3][3]; if (!ground_tri_world(&g_ground_tris[k], w)) continue;
                float d0 = (w[1][0]-w[0][0])*(sz-w[0][2]) - (w[1][2]-w[0][2])*(sx-w[0][0]);
                float d1 = (w[2][0]-w[1][0])*(sz-w[1][2]) - (w[2][2]-w[1][2])*(sx-w[1][0]);
                float d2 = (w[0][0]-w[2][0])*(sz-w[2][2]) - (w[0][2]-w[2][2])*(sx-w[2][0]);
                if (!((d0 >= 0 && d1 >= 0 && d2 >= 0) || (d0 <= 0 && d1 <= 0 && d2 <= 0))) continue;
                const AswRegEntry *re = asw_registry_entry(g_ground_tris[k].obj_index);
                const GameObject *o = (re && re->obj_index >= 0) ? objman_get(objman_get_global(), re->obj_index) : NULL;
                float h = (w[0][1] + w[1][1] + w[2][1]) / 3.0f;
                int leaf = -1;
                for (int ni = 0; ni < g_gbsp_node_count; ni++) {
                    const GbspNode *n = &g_gbsp_nodes[ni];
                    if (!n->leaf || !g_gbsp_refs) continue;
                    for (int q = 0; q < n->count; q++) if (g_gbsp_refs[n->start + q] == k) { leaf = ni; break; }
                    if (leaf >= 0) break;
                }
                fprintf(stderr, "[ground-scan] (%.0f, %.0f) Dreieck %d h~%.1f Objekt '%s' Flaeche %d erstes Blatt %d\n",
                        sx, sz, k, h, o ? o->name : "?", g_ground_tris[k].surface, leaf);
                hits++;
            }
            int ni = 0, guard = 0;
            while (ni >= 0 && ni < g_gbsp_node_count && guard++ < 4096 && !g_gbsp_nodes[ni].leaf) {
                const GbspNode *n = &g_gbsp_nodes[ni]; float d = n->p[0] * sx + n->p[1] * sz + n->p[2];
                ni = (0.0f > d) ? n->right : n->left;
            }
            fprintf(stderr, "[ground-scan] %d Dreiecke decken den Punkt; Abstieg endet in Blatt %d (%d Eintraege)\n",
                    hits, ni, (ni >= 0 && ni < g_gbsp_node_count) ? g_gbsp_nodes[ni].count : -1);
        }
    }
    /* (1271) the DC's own descent (FUN_8c077d9c) by default; HH_GROUND_TREE=0
     * = every ground triangle, the old way */
    static int tree = -1;
    if (tree < 0) { const char *e = getenv("HH_GROUND_TREE"); tree = !(e && e[0] == '0'); }
    if (tree && g_gbsp_nodes && g_gbsp_node_count > 0) {
        int ni = 0, guard = 0;
        while (ni >= 0 && ni < g_gbsp_node_count && guard++ < 4096) {
            const GbspNode *n = &g_gbsp_nodes[ni];
            if (n->leaf)
                return (g_gbsp_refs && n->count > 0)
                     ? ground_probe_core(x, y_from, z, out_y, out_surface, out_normal, g_gbsp_refs + n->start, n->count) : 0;
            float d = n->p[0] * x + n->p[1] * z + n->p[2];
            ni = (0.0f > d) ? n->right : n->left;
        }
        return 0;
    }
    return ground_probe_core(x, y_from, z, out_y, out_surface, out_normal, NULL, g_ground_count);
}

/* (1271) every ground triangle, for comparisons (HH_GROUND_CMP) */
int asw_ground_probe_all(float x, float y_from, float z, float *out_y, int *out_surface)
{
    return ground_probe_core(x, y_from, z, out_y, out_surface, NULL, NULL, g_ground_count);
}

/* (1271) The DC's descent: down the GBSP tree in XZ to ONE leaf, then only
 * that leaf's triangles.  Returns -1 when the level has no tree. */
int asw_ground_probe_tree(float x, float y_from, float z, float *out_y, int *out_surface)
{
    if (!g_gbsp_nodes || g_gbsp_node_count <= 0) return -1;
    int ni = 0, guard = 0;
    while (ni >= 0 && ni < g_gbsp_node_count && guard++ < 4096) {
        const GbspNode *n = &g_gbsp_nodes[ni];
        if (n->leaf) {
            if (!g_gbsp_refs || n->count <= 0) return 0;
            return ground_probe_core(x, y_from, z, out_y, out_surface, NULL, g_gbsp_refs + n->start, n->count);
        }
        float d = n->p[0] * x + n->p[1] * z + n->p[2];
        ni = (0.0f > d) ? n->right : n->left;
    }
    return 0;
}

/* (1282) FUN_8c078758: the GBSP leaf under (x, z) (same descent as
 * FUN_8c077d9c), then EVERY triangle of it -- no containment test -- as
 * the plane through corner 1 with normal unit((v0-v1) x (v2-v1)), its height
 * at (x, z) = (n.y*v1.y + (v1.x-x)*n.x + (v1.z-z)*n.z) / n.y.  Rank
 * (0x8c078bd4..0x8c078d86): the highest within 100 of y, else the highest
 * below y, else the lowest; a leaf with ONE triangle takes its height
 * without ranking (0x8c078972..0x8c078a3a).  0 = no tree / empty leaf. */
int asw_ground_height_rank(float x, float y, float z, float *out_y, int *out_surface)
{
    if (!g_gbsp_nodes || g_gbsp_node_count <= 0 || !g_gbsp_refs) return 0;
    int ni = 0, guard = 0;
    const GbspNode *leaf = NULL;
    while (ni >= 0 && ni < g_gbsp_node_count && guard++ < 4096) {
        const GbspNode *n = &g_gbsp_nodes[ni];
        if (n->leaf) { leaf = n; break; }
        float d = n->p[0] * x + n->p[1] * z + n->p[2];
        ni = (0.0f > d) ? n->right : n->left;
    }
    if (!leaf || leaf->count <= 0) return 0;
    float near_hi = -1e7f, below_hi = -1e7f, lowest = 1e7f;
    int s_near = -1, s_below = -1, s_low = -1, have_near = 0, have_below = 0, have_low = 0;
    for (int k = 0; k < leaf->count; k++) {
        int i = (int)g_gbsp_refs[leaf->start + k];
        if (i < 0 || i >= g_ground_count) continue;
        const GbspGroundTri *t = &g_ground_tris[i];
        float w[3][3];
        if (!ground_tri_world(t, w)) continue;
        float a[3] = { w[0][0]-w[1][0], w[0][1]-w[1][1], w[0][2]-w[1][2] };
        float b[3] = { w[2][0]-w[1][0], w[2][1]-w[1][1], w[2][2]-w[1][2] };
        float n[3] = { a[1]*b[2] - a[2]*b[1], a[2]*b[0] - a[0]*b[2], a[0]*b[1] - a[1]*b[0] };
        float l = sqrtf(n[0]*n[0] + n[1]*n[1] + n[2]*n[2]);
        if (l <= 0.0f) continue;
        n[0] /= l; n[1] /= l; n[2] /= l;
        if (n[1] == 0.0f) continue;
        float h = (n[1]*w[1][1] + (w[1][0]-x)*n[0] + (w[1][2]-z)*n[2]) / n[1];
        {   /* (1366) HH_GROUND_RANK_TRACE=1: every candidate of the leaf */
            static int tr = -1; if (tr < 0) { const char *e = getenv("HH_GROUND_RANK_TRACE"); tr = (e && e[0] == '1'); }
            if (tr) fprintf(stderr, "[ground-rank] (%.0f, %.0f, %.0f) Blatt %d/%d: Dreieck %d Flaeche %d h %.1f n.y %.2f\n",
                            x, y, z, k, leaf->count, i, t->surface, h, n[1]);
        }
        if (leaf->count == 1) {
            if (out_y) *out_y = h;
            if (out_surface) *out_surface = t->surface;
            return 1;
        }
        float dy = y - h;
        if (100.0f > fabsf(dy)) { if (h > near_hi) { near_hi = h; s_near = t->surface; have_near = 1; } }
        else if (dy > 0.0f)     { if (h > below_hi) { below_hi = h; s_below = t->surface; have_below = 1; } }
        else                    { if (lowest > h) { lowest = h; s_low = t->surface; have_low = 1; } }
    }
    if (have_near)       { if (out_y) *out_y = near_hi;  if (out_surface) *out_surface = s_near; }
    else if (have_below) { if (out_y) *out_y = below_hi; if (out_surface) *out_surface = s_below; }
    else if (have_low)   { if (out_y) *out_y = lowest;   if (out_surface) *out_surface = s_low; }
    else return 0;
    return 1;
}

static int ground_probe_core(float x, float y_from, float z, float *out_y, int *out_surface,
                             float out_normal[3], const uint16_t *list, int list_n)
{
    float best_below = -1e30f, best_above = 1e30f;
    int   surf_below = -1, surf_above = -1;
    float n_below[3] = { 0, 1, 0 }, n_above[3] = { 0, 1, 0 };
    for (int ii = 0; ii < list_n; ii++) {
        int i = list ? (int)list[ii] : ii;
        if (i < 0 || i >= g_ground_count) continue;
        const GbspGroundTri *t = &g_ground_tris[i];
        float w[3][3];
        if (!ground_tri_world(t, w)) continue;
        /* barycentric test in XZ */
        float x1 = w[0][0], z1 = w[0][2], x2 = w[1][0], z2 = w[1][2], x3 = w[2][0], z3 = w[2][2];
        float det = (z2 - z3) * (x1 - x3) + (x3 - x2) * (z1 - z3);
        if (fabsf(det) < 1e-6f) continue;
        float l1 = ((z2 - z3) * (x - x3) + (x3 - x2) * (z - z3)) / det;
        float l2 = ((z3 - z1) * (x - x3) + (x1 - x3) * (z - z3)) / det;
        float l3 = 1.0f - l1 - l2;
        const float eps = -1e-4f;
        if (l1 < eps || l2 < eps || l3 < eps) continue;
        float y = l1 * w[0][1] + l2 * w[1][1] + l3 * w[2][1];
        float n[3] = { 0, 1, 0 };
        if (out_normal) {
            float e1[3] = { w[1][0]-w[0][0], w[1][1]-w[0][1], w[1][2]-w[0][2] };
            float e2[3] = { w[2][0]-w[0][0], w[2][1]-w[0][1], w[2][2]-w[0][2] };
            n[0] = e1[1]*e2[2] - e1[2]*e2[1]; n[1] = e1[2]*e2[0] - e1[0]*e2[2]; n[2] = e1[0]*e2[1] - e1[1]*e2[0];
            float l = sqrtf(n[0]*n[0] + n[1]*n[1] + n[2]*n[2]);
            if (l > 1e-6f) { if (n[1] < 0.0f) l = -l; n[0] /= l; n[1] /= l; n[2] /= l; }
            else { n[0] = 0; n[1] = 1; n[2] = 0; }
        }
        if (y <= y_from + 50.0f) { if (y > best_below) { best_below = y; surf_below = t->surface; memcpy(n_below, n, sizeof n); } }
        else                     { if (y < best_above) { best_above = y; surf_above = t->surface; memcpy(n_above, n, sizeof n); } }
    }
    /* (1388) FUN_8c077d9c 0x8c077fdc..0x8c0782f6: after the static leaf, every
     * object of the BSPT leaf (FUN_8c012024, list leaf+0x14) of type 3 and
     * visible (+3) adds the COLS hulls of its model whose flags (+2) carry
     * 0x8000 -- through the hull's node (FUN_8c010f70 / FUN_8c010080), each
     * strip triangle kept when its unit normal has y > 0.001 (0x8c0782b8)
     * and it holds the point in XZ (FUN_8c0962ac) -- to the SAME candidate
     * list as the static triangles.  Flag 0x8000 sits on CRATESMALL, the
     * freight and lab elevators, DUMMY_BRIDGE, MANHOLELOCK_BAS and the dead
     * bodies: what one stands ON.  The port takes every visible object
     * (the leaf only narrows the search) and ranks with the static rule.
     * Surface of such a hit: 0 (the DC's material word S[0x30] for it is
     * not read).  HH_GROUND_HULLS=0 = alt. */
    if (g_gp_hulls) {
        ObjectManager *mgr = objman_get_global();
        for (int oi = 0; mgr && oi < mgr->count; oi++) {
            const GameObject *o = mgr->slots[oi];
            if (!o || !(o->flags & OBJ_FLAG_ACTIVE) || !(o->flags & OBJ_FLAG_VISIBLE)) continue;
            const AOBModel *md = o->aob_model;
            if (!md || md->hull_count <= 0) continue;
            for (int h = 0; h < md->hull_count; h++) {
                if (!(md->hulls[h].flags & 0x8000)) continue;
                for (int q = 0; q < md->hulls[h].ntri; q++) {
                    const uint16_t *tri = md->hull_tris[md->hulls[h].tri0 + q];
                    float w[3][3];
                    int bad = 0;
                    for (int c = 0; c < 3; c++) {
                        int vi = md->hulls[h].vert0 + tri[c];
                        if (tri[c] >= md->hulls[h].nvert || vi >= md->hull_nverts) { bad = 1; break; }
                        obj_hull_point_world(o, h, md->hull_verts[vi], w[c]);
                    }
                    if (bad) continue;
                    float e1[3] = { w[1][0]-w[0][0], w[1][1]-w[0][1], w[1][2]-w[0][2] };
                    float e2[3] = { w[2][0]-w[0][0], w[2][1]-w[0][1], w[2][2]-w[0][2] };
                    float n[3] = { e1[1]*e2[2] - e1[2]*e2[1], e1[2]*e2[0] - e1[0]*e2[2], e1[0]*e2[1] - e1[1]*e2[0] };
                    float l = sqrtf(n[0]*n[0] + n[1]*n[1] + n[2]*n[2]);
                    if (l < 1e-6f) continue;
                    n[0] /= l; n[1] /= l; n[2] /= l;
                    if (n[1] < 0.0f) { n[0] = -n[0]; n[1] = -n[1]; n[2] = -n[2]; }
                    if (!(n[1] > 0.001f)) continue;
                    float x1 = w[0][0], z1 = w[0][2], x2 = w[1][0], z2 = w[1][2], x3 = w[2][0], z3 = w[2][2];
                    float det = (z2 - z3) * (x1 - x3) + (x3 - x2) * (z1 - z3);
                    if (fabsf(det) < 1e-6f) continue;
                    float l1 = ((z2 - z3) * (x - x3) + (x3 - x2) * (z - z3)) / det;
                    float l2 = ((z3 - z1) * (x - x3) + (x1 - x3) * (z - z3)) / det;
                    float l3 = 1.0f - l1 - l2;
                    if (l1 < -1e-4f || l2 < -1e-4f || l3 < -1e-4f) continue;
                    float y = l1 * w[0][1] + l2 * w[1][1] + l3 * w[2][1];
                    if (y <= y_from + 50.0f) { if (y > best_below) { best_below = y; surf_below = 0; memcpy(n_below, n, sizeof n); g_gp_hull_obj = oi; } }
                    else                     { if (y < best_above) { best_above = y; surf_above = 0; memcpy(n_above, n, sizeof n); g_gp_hull_obj = oi; } }
                }
            }
        }
    }
    if (surf_below >= 0) {
        if (out_y) *out_y = best_below;
        if (out_surface) *out_surface = surf_below;
        if (out_normal) memcpy(out_normal, n_below, sizeof n_below);
        return 1;
    }
    if (surf_above >= 0) {
        if (out_y) *out_y = best_above;
        if (out_surface) *out_surface = surf_above;
        if (out_normal) memcpy(out_normal, n_above, sizeof n_above);
        return 1;
    }
    return 0;
}

/* (403) Die Laufprobe aus (393)/(395), jetzt fuer JEDE `.ASW`.
 *
 * Sie stand bis hierher im `GBSP`-Fall -- und damit lief sie nur fuer
 * Dateien, die ueberhaupt ein `GBSP` haben. Der Korpusdurchlauf aus (402)
 * meldete deshalb fuer sieben Archive "kein .ASW / kein GBSP", obwohl sie
 * sehr wohl eine `.ASW` tragen (5060HZ, HIGHPOLY, MAINMENU und vier
 * MOVIE-Archive): sie wurden nie geprueft, und das "0 Blindlaeufe
 * korpusweit" aus (402) galt fuer 54 von 61 Dateien, nicht fuer alle.
 * Ein Filter beweist nichts ueber das, was er wegfiltert.
 *
 * Der Teil, der wirklich `GBSP` braucht -- der groesste Objektindex der
 * Bodendreiecke --, wird nur gedruckt, wenn es Dreiecke gibt. */
static void asw_report_walk(const uint8_t *data, int file_size)
{
        /* Die Probe aus todo.md (393), jetzt aus dem Port statt aus
         * Python: passt jeder Objektindex der Dreiecke in das
         * gemeinsame Register? Ein "max < Anzahl" allein waere
         * schwach, darum wird der GROESSTE Index mitgedruckt -- er
         * muss die Grenze beruehren, nicht bloss unterschreiten. */
        int mx = -1;
        for (int k = 0; k < g_ground_count; k++)
            if (g_ground_tris[k].obj_index > mx)
                mx = (int)g_ground_tris[k].obj_index;
        /* Zum Vergleich: wieviele OBJS/LGTS-Marken stehen ueberhaupt
         * in der Datei? Ein reiner Bytescan zaehlt auch Zufallstreffer
         * mit, ist aber die einzige vom Tag-Lauf UNABHAENGIGE Zahl --
         * und genau die braucht es, um zu sehen, ob der Lauf
         * vollstaendig ist. */
        int scan_objs = 0, scan_lgts = 0;
        for (int k = 0; k + 4 <= file_size; k++) {
            if (!memcmp(data + k, "OBJS", 4)) scan_objs++;
            else if (!memcmp(data + k, "LGTS", 4)) scan_lgts++;
        }

        /* (395) Wo genau verliert der Lauf die Saetze? Die Offsets
         * beider Zaehlungen nebeneinanderlegen und die ERSTE Marke
         * ausdrucken, die der Bytescan sieht und der Lauf nicht --
         * mitsamt den Bytes davor, denn die verraten, welcher
         * Unterparser darueber hinweggelaufen ist. */
        {
            int first_missed = -1, missed = 0, extra = 0;
            for (int k = 0; k + 4 <= file_size; k++) {
                int is_objs = !memcmp(data + k, "OBJS", 4);
                int is_lgts = !is_objs && !memcmp(data + k, "LGTS", 4);
                if (!is_objs && !is_lgts) continue;
                int seen = 0;
                for (int r = 0; r < g_registry_count; r++)
                    if (g_registry[r].file_off == k) { seen = 1; break; }
                if (!seen) {
                    missed++;
                    if (first_missed < 0) first_missed = k;
                }
            }
            /* Gegenrichtung: sieht der Lauf Marken, die im Bytestrom
             * gar nicht stehen? Das waere ein Fehler in DIESER Probe,
             * und ohne die Frage wuerde er unbemerkt bleiben. */
            for (int r = 0; r < g_registry_count; r++) {
                int k = g_registry[r].file_off;
                if (k < 0 || k + 4 > file_size ||
                    (memcmp(data + k, "OBJS", 4) && memcmp(data + k, "LGTS", 4)))
                    extra++;
            }
            /* (427) Die `SUNL`-Lichter stehen absichtlich nicht im Register
             * (417). Der Bytescan sieht sie trotzdem, und ohne diese
             * Verrechnung meldet die Probe die eigene, gewollte Aenderung als
             * Fehler -- im Korpuslauf waren das 53 Archive, die wie eine
             * Regression aussahen und keine war. */
            missed -= g_sunl_skipped;
            if (missed < 0) missed = 0;
            fprintf(stderr, "[asw] Offsetvergleich: %d Marken nur im Bytestrom, "
                            "%d nur im Lauf (%d SUNL-Lichter fehlen absichtlich)",
                    missed, extra, g_sunl_skipped);
            if (first_missed >= 0) {
                fprintf(stderr, ", erste Luecke bei 0x%x (%.4s), davor:",
                        first_missed, (const char *)(data + first_missed));
                for (int b = 24; b >= 1; b--)
                    if (first_missed - b >= 0)
                        fprintf(stderr, " %02x", data[first_missed - b]);
                /* Die letzte Marke VOR der Luecke, die der Lauf noch
                 * gesehen hat: sie benennt den Unterparser. */
                int prev = -1, prev_i = -1;
                for (int r = 0; r < g_registry_count; r++)
                    if (g_registry[r].file_off < first_missed &&
                        g_registry[r].file_off > prev) {
                        prev = g_registry[r].file_off; prev_i = r;
                    }
                if (prev >= 0)
                    fprintf(stderr, "\n[asw]   letzte gesehene Marke davor: "
                                    "Register[%d] %s bei 0x%x (%d Bytes davor)",
                            prev_i,
                            g_registry[prev_i].kind == ASW_REG_LGTS ? "LGTS" : "OBJS",
                            prev, first_missed - prev);
            }
            fprintf(stderr, "\n");
        }
        fprintf(stderr, "[asw] Register: %d Eintraege (%d OBJS + %d LGTS), "
                        "im Bytestrom %d + %d = %d",
                g_registry_count, g_reg_objs, g_reg_lgts,
                scan_objs, scan_lgts, scan_objs + scan_lgts);
        /* Der Dreiecksindex ist nur eine Aussage, wenn es Dreiecke gibt.
         * Vorher stand hier bei `GBSP`-losen Dateien "groesster
         * Dreiecksindex -1 -> passt" -- ein Urteil ueber nichts. */
        if (g_ground_count > 0)
            fprintf(stderr, ", groesster Dreiecksindex %d -> %s", mx,
                    (mx < g_registry_count) ? "passt"
                    : (mx < scan_objs + scan_lgts) ? "PASST NICHT (Bytestrom wuerde reichen)"
                    : "PASST NICHT (auch der Bytestrom nicht)");
        else
            fprintf(stderr, ", keine Bodendreiecke");
        fprintf(stderr, "\n");
}

/* (418) LOD-Auswahl aus der DATEI statt aus dem Namen.
 *
 * Die Gruppe steht seit (417) fest: ein `LODdummy_*` traegt `LODM(count)`,
 * die folgenden `count` Registerplaetze sind seine Stufen, jede mit einem
 * `LODO(gruppenindex, stufe)`. Kein Namensvergleich noetig -- und genau der
 * hat in `BEACHAREA` 914 von 1296 LOD-Objekten nicht einmal erkannt (415).
 *
 * Welche Stufe gezeigt wird, ist NICHT aus dem ROM abgeleitet: dort
 * entscheidet die Entfernung je Bild, und die Einheit der `LODM`-Werte ist
 * offen (416). Vorgabe ist **Stufe 0**, und das ist gemessen, nicht geraten:
 * ein Bildpaar auf `LODdummy_Car_acura01` zeigt mit der alten Namensregel
 * ein Auto mit **schwarzen Loechern statt Raedern**, mit Stufe 0 dasselbe
 * Auto mit ausmodellierten Speichenfelgen (46 % der Bildpunkte verschieden).
 * Die Namensregel behaelt naemlich die GROEBSTE Stufe -- `=grob` liefert ein
 * bildpunktgleiches Ergebnis zu ihr.
 *
 * `HH_ASW_LODFILE=grob` zeigt die hoechste Stufe, `=dummy` nur den
 * Stellvertreter, `=name` schaltet auf das alte Namensverfahren zurueck.
 *
 * Gibt die Zahl der versteckten Objekte zurueck, oder -1 wenn nicht aktiv. */
/* (433) LOD-Auswahl nach Kameratiefe -- die Regel aus (421)/(422), gebaut.
 *
 * Der ROM (FUN_8c0c503c) transformiert die Objektposition in den Kameraraum
 * und vergleicht deren **Z**, also die vorzeichenbehaftete Tiefe entlang der
 * Blickachse (422). Hier ist das dasselbe wie `dot(objpos - auge, blick)`.
 * Die Schwelle je Stufe (421):
 *
 *     f >= 0:  f                          (absolut, Dateiwert schon x100)
 *     f <  0:  -f * bezug * 0.01          (Bruchteil der Bezugsentfernung)
 *
 * `bezug` ist auf der DC 20000 (8000 nur in `S69_DN`, siehe FUN_8c04d58c;
 * (1998): hier stand es vertauscht). Die
 * Schleife nimmt die erste Stufe, deren Schwelle groesser als die Tiefe ist.
 *
 * Der Port hat keine Bild-fuer-Bild-Auswahl; diese Funktion ist der fertige
 * Kern dafuer und wird bisher nur von `scene_preview` benutzt. Rueckgabe:
 * Zahl der ausgeblendeten Objekte, oder -1 wenn es keine LOD-Gruppen gibt. */
static int g_docks_night;     /* E4_DOCKS_NIGHT.ASW is loaded: the level S69_DN */
/* (1998) G_8c23fcc0, FUN_8c04d58c: 8000 in S69_DN, else 20000 (five savestates) */
static float asw_draw_distance(void) { return g_docks_night ? 8000.0f : 20000.0f; }

/* ---- (2008) Portal visibility, FUN_8c1158e0 .. FUN_8c012060 -----------
 * From the camera's cell (FUN_8c012024) through the portals: each cell's
 * objects against the current planes and the far plane (FUN_8c0121d8), each
 * portal clipped by them (FUN_8c01220e / FUN_8c01227a, eps 0.01), the planes
 * through the eye and the edges of what is left (FUN_8c012348: b x a) bound
 * the view into the next cell.  Runs in all savestates (0x8c14b498 bit 2,
 * 32..68 fixed objects a frame).  HH_PORTAL_OLD=1 = view cone only. */
#define VIS_V 48
static float s_vis_eye[3], s_vis_far[4];
static int   s_vis_steps, s_vis_seen;

static int vis_clip(const float pl[4], const float *in, int n, float *out)
{
    int m = 0;
    for (int i = 0; i < n; i++) {
        const float *a = in + 3 * ((i + n - 1) % n), *b = in + 3 * i;
        float da = pl[0] * a[0] + pl[1] * a[1] + pl[2] * a[2] + pl[3];
        float db = pl[0] * b[0] + pl[1] * b[1] + pl[2] * b[2] + pl[3];
        if (((da > 0.01f && db < -0.01f) || (da < -0.01f && db > 0.01f)) && m < VIS_V) {
            float t = da / (da - db);
            for (int k = 0; k < 3; k++) out[3 * m + k] = a[k] + (b[k] - a[k]) * t;
            m++;
        }
        if (db >= -0.01f && m < VIS_V) { memcpy(out + 3 * m, b, 12); m++; }
    }
    return m < 3 ? 0 : m;
}

static void vis_walk(ObjectManager *mgr, int cell, const float (*pl)[4], int npl)
{
    if (cell < 0 || cell >= s_vis_n || ++s_vis_steps > 20000) return;
    VisCell *C = &s_vis[cell];
    C->busy = 1;
    for (int i = 0; i < C->n_obj; i++) {
        int sl = C->obj[i];
        if (sl < 0 || sl >= s_vis_slots || s_vis_stamp[sl] == s_vis_now) continue;
        const GameObject *o = objman_get(mgr, sl);
        if (!o) continue;
        const float *c = o->bounds; int in = 1;
        for (int k = 0; k <= npl && in && c[3] > 0.0f; k++) {
            const float *p = k < npl ? pl[k] : s_vis_far;
            if (!(p[0] * c[0] + p[1] * c[1] + p[2] * c[2] + p[3] > -c[3])) in = 0;
        }
        if (in) { s_vis_stamp[sl] = s_vis_now; s_vis_seen++; }
    }
    for (int i = 0; i < C->n_portal; i++) {
        const CellPortal *P = &C->portal[i];
        if (P->n < 3 || P->to >= s_vis_n || s_vis[P->to].busy) continue;
        float A[VIS_V * 3], B[VIS_V * 3]; int n = P->n;
        memcpy(A, P->v, (size_t)n * 12);
        for (int k = 0; k <= npl && n; k++) {
            n = vis_clip(k < npl ? pl[k] : s_vis_far, A, n, B);
            memcpy(A, B, (size_t)n * 12);
        }
        if (!n) continue;
        float np[VIS_V][4]; int m = 0;
        for (int k = 0; k < n; k++) {
            const float *q = A + 3 * ((k + n - 1) % n), *r = A + 3 * k;
            float a[3] = { q[0] - s_vis_eye[0], q[1] - s_vis_eye[1], q[2] - s_vis_eye[2] };
            float b[3] = { r[0] - s_vis_eye[0], r[1] - s_vis_eye[1], r[2] - s_vis_eye[2] };
            float x = b[1] * a[2] - b[2] * a[1], y = b[2] * a[0] - b[0] * a[2], z = b[0] * a[1] - b[1] * a[0];
            float l = sqrtf(x * x + y * y + z * z);
            if (l < 1e-3f) continue;                  /* two points in one line with the eye: no edge */
            np[m][0] = x / l; np[m][1] = y / l; np[m][2] = z / l;
            np[m][3] = -(np[m][0] * s_vis_eye[0] + np[m][1] * s_vis_eye[1] + np[m][2] * s_vis_eye[2]);
            m++;
        }
        vis_walk(mgr, P->to, (const float (*)[4])np, m);
    }
    C->busy = 0;
}

void asw_visibility_update(ObjectManager *mgr, const float eye[3], const float dir[3])
{
    static int old = -1, tr = -1;
    if (old < 0) { const char *e = getenv("HH_PORTAL_OLD"); old = e && e[0] == '1'; tr = getenv("HH_PORTAL_TRACE") ? 1 : 0; }
    s_vis_active = 0;
    if (old || !mgr || !s_vis_n || !s_cell_nodes) return;
    if (!s_vis_ready) {                               /* registry place -> object slot, once per level */
        s_vis_ready = 1; s_vis_slots = mgr->count;
        s_vis_stamp = (unsigned *)calloc((size_t)s_vis_slots + 1, sizeof(unsigned));
        s_vis_known = (uint8_t *)calloc((size_t)s_vis_slots + 1, 1);
        s_vis_pos   = (float (*)[3])calloc((size_t)s_vis_slots + 1, sizeof(*s_vis_pos));
        if (!s_vis_stamp || !s_vis_known || !s_vis_pos) { s_vis_slots = 0; return; }
        for (int k = 0; k < s_vis_slots; k++) { const GameObject *o = objman_get(mgr, k); if (o) memcpy(s_vis_pos[k], o->bounds, 12); }
        for (int c = 0; c < s_vis_n; c++)
            for (int k = 0; k < s_vis[c].n_obj; k++) {
                int r = s_vis[c].obj[k], sl = r < g_registry_count ? g_registry[r].obj_index : -1;
                if (sl >= s_vis_slots) sl = -1;
                s_vis[c].obj[k] = sl;
                if (sl >= 0) s_vis_known[sl] = 1;
            }
    }
    float fr[6][4];
    int cell = asw_cell_at(eye);
    if (!s_vis_slots || cell < 0 || !camera_frustum_planes(fr)) return;
    if (!s_vis[cell].n_portal && !s_vis[cell].n_obj) return;      /* solid space (a free camera): cone only */
    float l = sqrtf(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]), D = asw_draw_distance();
    if (l < 1e-6f) return;
    for (int k = 0; k < 3; k++) { s_vis_eye[k] = eye[k]; s_vis_far[k] = -dir[k] / l; }
    s_vis_far[3] = (dir[0] * eye[0] + dir[1] * eye[1] + dir[2] * eye[2]) / l + D;
    if (++s_vis_now == 0) s_vis_now = 1;
    s_vis_steps = s_vis_seen = 0;
    vis_walk(mgr, cell, (const float (*)[4])fr, 4);
    s_vis_active = 1;
    static int n = 0;
    if (tr && n++ % 50 == 0) fprintf(stderr, "[portal] Zelle %d: %d Objekte sichtbar, %d Zellenbesuche\n", cell, s_vis_seen, s_vis_steps);
}

int asw_slot_visible(int slot)
{
    if (!s_vis_active || slot < 0 || slot >= s_vis_slots || !s_vis_known[slot] || s_vis_stamp[slot] == s_vis_now) return 1;
    const GameObject *o = objman_get(objman_get_global(), slot);
    return o && (fabsf(o->bounds[0] - s_vis_pos[slot][0]) > 1.0f || fabsf(o->bounds[1] - s_vis_pos[slot][1]) > 1.0f ||
                 fabsf(o->bounds[2] - s_vis_pos[slot][2]) > 1.0f);
}

int asw_lod_select_by_depth(const float eye[3], const float fwd[3], float reference)
{
    ObjectManager *mgr = objman_get_global();
    if (!mgr || g_lodm_count == 0) return -1;
    if (!(reference > 0.0f)) reference = asw_draw_distance();

    int hidden = 0;
    int pick[8] = {0};
    for (int i = 0; i < g_lodm_count; i++) {
        AswLodmEntry *e = &g_lodm[i];
        int grp = e->owner_reg;
        if (grp < 0 || grp >= g_registry_count) continue;

        /* Tiefe des Gruppenankers -- der Stellvertreter traegt die Lage. */
        int anchor = g_registry[grp].obj_index;
        GameObject *a = (anchor >= 0) ? objman_get(mgr, anchor) : NULL;
        if (!a) continue;
        float d[3] = { a->pos[0] - eye[0], a->pos[1] - eye[1], a->pos[2] - eye[2] };
        float depth = d[0]*fwd[0] + d[1]*fwd[1] + d[2]*fwd[2];

        /* Erste Stufe, deren Schwelle groesser als die Tiefe ist. */
        int want = e->stored - 1;
        for (int k = 0; k < e->stored; k++) {
            /* `dist[]` haelt die ROHEN Dateiwerte -- die Skalierung mit 100
             * macht auf der DC der Lader (419), nicht die Datei. Also hier:
             *   f >= 0:  Schwelle = f * 100          (absolut)
             *   f <  0:  Schwelle = -f * bezug       (Bruchteil, das *100 des
             *                                        Laders und das *0.01 des
             *                                        Verbrauchers heben sich)
             * Der erste Anlauf liess das `*100` weg, und die Messung zeigte
             * es sofort: Stufe 1 kam bei keiner Entfernung je vor, der Sprung
             * ging immer 0 -> 2. Bei drei Schwellen ist eine nie gewaehlte
             * mittlere kein Zufall. */
            float f = e->dist[k];
            float thr = (f >= 0.0f) ? f * 100.0f : -f * reference;
            if (thr > depth) { want = k; break; }
        }

        if (want >= 0 && want < 8) pick[want]++;
        for (int j = 0; j < g_lodo_count; j++) {
            if (g_lodo[j].ref_reg != grp) continue;
            int oi = (g_lodo[j].owner_reg >= 0 && g_lodo[j].owner_reg < g_registry_count)
                   ? g_registry[g_lodo[j].owner_reg].obj_index : -1;
            if (oi < 0) continue;
            GameObject *o = objman_get(mgr, oi);
            if (!o) continue;
            if (g_lodo[j].level == want) {
                o->flags |= OBJ_FLAG_VISIBLE;
            } else if (o->flags & OBJ_FLAG_VISIBLE) {
                o->flags &= ~OBJ_FLAG_VISIBLE;
                hidden++;
            }
        }
        if (a->flags & OBJ_FLAG_VISIBLE) { a->flags &= ~OBJ_FLAG_VISIBLE; hidden++; }
    }
    fprintf(stderr, "[asw] LOD nach Tiefe: gewaehlte Stufen");
    for (int k = 0; k < 8; k++) if (pick[k]) fprintf(stderr, " %d=%d", k, pick[k]);
    fprintf(stderr, "\n");
    return hidden;
}

static int lod_cull_from_file(ObjectManager *mgr)
{
    const char *mode = getenv("HH_ASW_LODFILE");
    if (!mode || !*mode) mode = "fein";
    if (!strcmp(mode, "name")) return -1;
    /* (434) `tiefe` waehlt je Bild neu -- dann darf beim Laden gar nicht
     * vorgewaehlt werden. Vorher lief erst diese Auswahl und die
     * Tiefenauswahl korrigierte hinterher; das Ergebnis war zwar richtig,
     * aber der Zustand dazwischen war es nicht, und eine spaetere Kamera
     * ohne Tiefenlauf haette die Vorauswahl geerbt. */
    if (!strcmp(mode, "tiefe")) {
        fprintf(stderr, "[asw] LOD: keine Vorauswahl beim Laden, "
                        "die Tiefenauswahl entscheidet je Bild\n");
        return 0;
    }
    int want_coarse = !strcmp(mode, "grob");
    int want_dummy  = !strcmp(mode, "dummy");

    int hidden = 0, groups = 0, tiers = 0;
    for (int i = 0; i < g_lodm_count; i++) {
        int grp = g_lodm[i].owner_reg;
        if (grp < 0 || grp >= g_registry_count) continue;
        groups++;
        /* Stufen dieser Gruppe einsammeln und die gewuenschte bestimmen. */
        int best_lv = want_coarse ? -1 : 0x7fffffff, best_obj = -1;
        for (int j = 0; j < g_lodo_count; j++) {
            if (g_lodo[j].ref_reg != grp) continue;
            tiers++;
            int oi = (g_lodo[j].owner_reg >= 0 && g_lodo[j].owner_reg < g_registry_count)
                   ? g_registry[g_lodo[j].owner_reg].obj_index : -1;
            if (oi < 0) continue;
            if (want_coarse ? (g_lodo[j].level > best_lv)
                            : (g_lodo[j].level < best_lv)) {
                best_lv = g_lodo[j].level; best_obj = oi;
            }
        }
        int dummy_obj = g_registry[grp].obj_index;
        int keep = want_dummy ? dummy_obj : best_obj;
        /* Alles andere der Gruppe ausblenden -- inklusive des
         * Stellvertreters, wenn eine Stufe gewaehlt wurde. */
        for (int j = 0; j < g_lodo_count; j++) {
            if (g_lodo[j].ref_reg != grp) continue;
            int oi = (g_lodo[j].owner_reg >= 0 && g_lodo[j].owner_reg < g_registry_count)
                   ? g_registry[g_lodo[j].owner_reg].obj_index : -1;
            if (oi < 0 || oi == keep) continue;
            GameObject *o = objman_get(mgr, oi);
            if (o && (o->flags & OBJ_FLAG_VISIBLE)) { o->flags &= ~OBJ_FLAG_VISIBLE; hidden++; }
        }
        if (dummy_obj >= 0 && dummy_obj != keep) {
            GameObject *o = objman_get(mgr, dummy_obj);
            if (o && (o->flags & OBJ_FLAG_VISIBLE)) { o->flags &= ~OBJ_FLAG_VISIBLE; hidden++; }
        }
    }
    fprintf(stderr, "[asw] LOD aus der Datei (%s): %d Gruppen, %d Stufen, "
                    "%d Objekte ausgeblendet\n", mode, groups, tiers, hidden);
    return hidden;
}

/* (428) Der Kopf eines `INMA`/`INOB`-Blocks, EINMAL.
 *
 * Beide Zweige haben ihn bisher in eigenen Kopien gelesen, und beide Kopien
 * hatten denselben Fehler an verschiedenen Stellen: der INMA-Zweig kannte
 * die `LODM`/`LODO`-Vorspann-Folge gar nicht (426), der INOB-Zweig nur ein
 * einzelnes `LODO` (427). Zusammen kostete das 63 + 780 Bloecke in drei
 * Levels. Zwei Kopien derselben Grammatik driften auseinander -- deshalb
 * jetzt eine.
 *
 * Grammatik, so wie sie im Korpus vorkommt:
 *
 *     ( LODM u16 count, count x f32 | LODO u16 index, u16 stufe )*
 *     NAME u16 len, bytes
 *     ( RADI 4 | BBOX 24 | ALPA 1 )*
 *     MATR 48
 *
 * `LODM`/`LODO` werden dabei fuer die LOD-Buchhaltung mitgeschrieben.
 * Rueckgabe: der Offset hinter `MATR`, oder der Stand, an dem der Lauf
 * abbrach. `*got_matr` sagt, ob es so weit kam. */
static int asw_read_prop_header(const uint8_t *data, int offset, int end,
                                char *name, size_t name_sz,
                                float matr[12], int *got_matr)
{
    *got_matr = 0;
    if (name_sz) name[0] = '\0';

    /* Vorspann: beliebig viele LODM/LODO in beliebiger Reihenfolge. */
    while (offset + 4 <= end) {
        uint32_t t;
        memcpy(&t, data + offset, 4);
        if (t == TAG_LODO && offset + 8 <= end) {
            uint16_t li = 0, ll = 0;
            memcpy(&li, data + offset + 4, 2);
            memcpy(&ll, data + offset + 6, 2);
            asw_lodo_add(g_registry_count - 1, (int)li, (int)ll);
            offset += 8;
            continue;
        }
        if (t == TAG_LODM && offset + 6 <= end) {
            uint16_t lc = 0;
            memcpy(&lc, data + offset + 4, 2);
            int payload = offset + 6;
            int avail = (end - payload) / 4;
            asw_lodm_add(g_registry_count - 1, (int)lc, data + payload, avail);
            offset = payload + (int)lc * 4;
            if (offset > end) offset = end;
            continue;
        }
        break;
    }

    if (offset + 4 > end) return offset;
    uint32_t tag;
    memcpy(&tag, data + offset, 4);
    if (tag != TAG_NAME) return offset;          /* ohne Namen kein Prop */
    offset = parse_name_tag(data, offset + 4, end, name, (int)name_sz);

    while (offset + 4 <= end) {
        uint32_t stag;
        memcpy(&stag, data + offset, 4);
        offset += 4;
        if (stag == TAG_RADI) {
            if (offset + 4 <= end) offset += 4;
        } else if (stag == TAG_BBOX) {
            if (offset + 24 <= end) offset += 24;
        } else if (stag == TAG_ALPA) {
            if (offset + 1 <= end) offset += 1;
        } else if (stag == TAG_MATR) {
            if (offset + 48 <= end) {
                memcpy(matr, data + offset, 48);
                *got_matr = 1;
                offset += 48;
            }
            break;
        } else {
            offset -= 4;
            break;
        }
    }
    return offset;
}

/* (1227) HH_AOB_SUM for a world: every static object's parsed geometry in
 * file order, against recomp's BENCH_ASW (ROM FUN_8c0bc854). */
static AobSum g_asw_sum;
static int g_asw_sum_on;

int asw_load(const char *path, ObjectManager *mgr)
{
    g_asw_sum_on = getenv("HH_AOB_SUM") != NULL;
    if (g_asw_sum_on) aob_sum_init(&g_asw_sum);
    if (!game_ahf_find_entry(path)) {
        fprintf(stderr, "[asw] not found: %s\n", path);
        return -1;
    }
    /* Bodendreiecke und Register gehoeren zum Level, nicht zum Vorgaenger. */
    asw_ground_tris_reset();
    asw_registry_reset();
    asw_tl_reset();   /* (1203) */
    glow_recv_reset();                                   /* (1144) */
    g_sunl_pending = g_sunl_skipped = 0;
    free(g_lodo); g_lodo = NULL; g_lodo_count = g_lodo_cap = 0;
    free(g_lodm); g_lodm = NULL; g_lodm_count = g_lodm_cap = 0;
    g_gap_calls = g_gap_bad = g_gap_lost_objs = 0;
    int file_size = game_ahf_entry_size();
    const uint8_t *data = (const uint8_t *)game_ahf_entry_data();
    if (!data || file_size < 12) {
        fprintf(stderr, "[asw] bad data: %s\n", path);
        return -2;
    }

    asw_clear_lights();
    g_docks_night = strstr(path, "DOCKS_NIGHT") || strstr(path, "Docks_Night") || strstr(path, "docks_night");

    int offset = 0;
    int objects_created = 0;
    int in_object = 0;
    int expect_name = 0;
    char current_name[128] = {0};
    int name_known = 0;
    int lod_start = mgr->count;

    while (offset + 4 <= file_size) {
        uint32_t tag;
        memcpy(&tag, data + offset, 4);
        offset += 4;

        /* (395) Rohspur des Hauptlaufs: welche Marke sieht er an welchem
         * Offset? HH_ASW_TRACE=<hex_von>:<hex_bis> begrenzt das Fenster. */
        {
            static int tr_lo = -2, tr_hi = 0;
            if (tr_lo == -2) {
                const char *e = getenv("HH_ASW_TRACE");
                tr_lo = -1;
                if (e && *e) { tr_lo = (int)strtol(e, NULL, 16);
                               const char *c = strchr(e, ':');
                               tr_hi = c ? (int)strtol(c + 1, NULL, 16) : 0x7fffffff; }
            }
            if (tr_lo >= 0 && offset - 4 >= tr_lo && offset - 4 <= tr_hi)
                fprintf(stderr, "[asw-trace] 0x%06x %.4s\n", offset - 4,
                        (const char *)&tag);
        }

        switch (tag) {
        case TAG_WRLD:
        case TAG_VERS:
            break;

        case TAG_SUNL:
            /* (417) Die naechste LGTS ist die globale Sonne. Der ROM legt
             * sie NICHT in das Objektregister -- das ist die Erklaerung fuer
             * die Verschiebung um eins zwischen Dateiindex und Registerplatz
             * (siehe unten). `HH_ASW_SUNL=0` stellt das alte Mitzaehlen her. */
            g_sunl_pending = 1;
            /* Zero-payload marker. In the ROM (FUN_8c0bc854, the .ASW world
               loader) SUNL is a one-shot flag: the LGTS that follows it becomes
               a global, name-addressable light rather than an ordinary one.
               The distinction only matters to the name-lookup path
               (FUN_8c0c69dc), which the port does not have yet, so both kinds
               are parsed identically here. */
            break;

        case TAG_LGTS: {
            int reg = -1;                    /* (1994) */
            {
                static int skip_sun = -1;
                if (skip_sun < 0) {
                    const char *e = getenv("HH_ASW_SUNL");
                    skip_sun = (e && e[0] == '0') ? 0 : 1;
                }
                if (g_sunl_pending && skip_sun) { g_sunl_pending = 0; g_sunl_skipped++; }
                else { reg = g_registry_count; asw_registry_add(ASW_REG_LGTS, offset - 4); }
                g_sunl_pending = 0;
            }
            /* Was: a hand-fitted parse that read the colour at a guessed offset,
               treated LGTS as a fixed 28-byte record, and stopped at NOPO --
               leaving 'offset' inside the block's own sub-tag stream, so the
               outer loop resumed on HOTS. It also left the trailing colour
               triple documented as "meaning unconfirmed (fog colour? unused
               padding?)".
               Both are now answered from the ROM: the header really is 28 bytes
               on every shipped file, but because it is a budget-driven prefix
               rather than a fixed record; and the trailing triple is the light's
               second colour (record +0x2c), which the ROM gathers every frame
               and never reads (todo.md (71)). So declining to apply it as
               ambient was the right call for a reason nobody had yet. */
            AswLight l;
            int next = lgts_parse_block(data, offset, file_size, &l);
            if (next < 0) {
                fprintf(stderr, "[asw] malformed LGTS at %d\n", offset - 4);
                goto done_lights;
            }
            {   /* (1216) HH_LGTS_DUMP=<file>: the parsed light, for recomp/bench */
                const char *dp = getenv("HH_LGTS_DUMP");
                FILE *df = dp ? fopen(dp, "a") : NULL;
                if (df) {
                    fprintf(df, "%s off %d typ %d f1d %u f1e %u rogr %u pos %d dir %d anim %d"
                                " colA %.9g %.9g %.9g colB %.9g %.9g %.9g P %.9g %.9g %.9g D %.9g %.9g %.9g"
                                " HOTS %.9g FALL %.9g INTE %.9g CONT %.9g FASR %.9g FAER %.9g NAER %.9g name %s\n",
                            path, offset, l.type, l.flag_1d, l.flag_1e, l.rogr, l.has_pos, l.has_dir, l.has_anim,
                            l.colour[0], l.colour[1], l.colour[2], l.colour_b[0], l.colour_b[1], l.colour_b[2],
                            l.pos[0], l.pos[1], l.pos[2], l.dir[0], l.dir[1], l.dir[2],
                            l.hotspot, l.falloff, l.intensity, l.contrast, l.far_start, l.far_end, l.near_end,
                            l.name[0] ? l.name : "-");
                    fclose(df);
                }
            }
            offset = next;
            l.reg = reg;
            asw_add_light(&l);

            /* Drive the single GL directional light from the first sun found,
               matching the previous behaviour now that the bytes are right. */
            if (l.type == ASW_LIGHT_SUN && l.has_dir) {
                kmySetLightDiffuse(l.colour[0], l.colour[1], l.colour[2], 1.0f);
                /* NOPO stores the direction the light travels; GL_POSITION for a
                   directional light wants the direction toward the source. */
                kmySetLightDir(-l.dir[0], -l.dir[1], -l.dir[2]);
                kmySetLighting(1);
            }
        done_lights:
            break;
        }

        case TAG_WSND: {
            /* World sound nodes: u16 count, then per entry:
               u16 name_len + u16 flags + char[name_len] path (dev short form e.g. "Environment\COKE_Loop.wav")
               + 10 fields (3 f32 params, 2 f32 zeros, 2 u32 ones, 3 f32 world XYZ). */
            if (offset + 2 > file_size) break;
            uint16_t wsnd_count;
            memcpy(&wsnd_count, data + offset, 2); offset += 2;
            for (int wi = 0; wi < (int)wsnd_count && offset + 4 <= file_size; wi++) {
                uint16_t name_len;
                memcpy(&name_len, data + offset, 2); offset += 2;
                offset += 2; /* flags */
                if (name_len == 0 || offset + name_len + 40 > file_size) {
                    offset += name_len;
                    break;
                }
                char wsnd_name[256] = {0};
                int cn = name_len < (int)sizeof(wsnd_name) ? name_len : (int)sizeof(wsnd_name)-1;
                memcpy(wsnd_name, data + offset, cn);
                offset += name_len;
                /* 40-byte block: f32 ref_dist, f32 max_dist, f32 gain, f32*2 zeros,
                   u32*2 ones, f32 world_x, f32 world_y, f32 world_z */
                float ref_dist, max_dist, gain, wx, wy, wz;
                memcpy(&ref_dist, data + offset +  0, 4);
                memcpy(&max_dist, data + offset +  4, 4);
                memcpy(&gain,     data + offset +  8, 4);
                memcpy(&wx,       data + offset + 28, 4);
                memcpy(&wy,       data + offset + 32, 4);
                memcpy(&wz,       data + offset + 36, 4);
                offset += 40;
                int32_t cents, layer, loop, start;            /* (1934) */
                memcpy(&cents, data + offset - 28, 4); memcpy(&layer, data + offset - 24, 4);
                memcpy(&loop,  data + offset - 20, 4); memcpy(&start, data + offset - 16, 4);
                pos_audio_add_level_sound(wsnd_name, wx, wy, wz, ref_dist, max_dist, gain,
                                          cents, layer, loop != 0, start != 0);
            }
            break;
        }

        /* (408) `LODO` steht nicht nur als erstes Schild eines INOB-Blocks,
         * sondern auch im gewoehnlichen Strom. Dort wurde es bisher gar nicht
         * erkannt und lief in den Resync -- der Bytestromvergleich zeigte
         * 454 von 1045 gelesenen Marken. Nutzlast: zwei u16
         * (Registerindex, Stufe), ROM: FUN_8c0bade4 Fall 3. */
        /* (416) `LODM` im gewoehnlichen Strom: `u16 count` + `count x f32`.
         * Bisher lief es hier in den Resync -- der Bytestromvergleich sagt,
         * wieviele Marken der Lauf sieht. */
        case TAG_LODM: {
            if (offset + 2 > file_size) break;
            uint16_t lc = 0;
            memcpy(&lc, data + offset, 2);
            offset += 2;
            int avail = (file_size - offset) / 4;
            asw_lodm_add(g_registry_count - 1, (int)lc, data + offset, avail);
            offset += (int)lc * 4;
            if (offset > file_size) offset = file_size;
            break;
        }

        case TAG_LODO: {
            if (offset + 4 > file_size) break;
            uint16_t li = 0, ll = 0;
            memcpy(&li, data + offset,     2);
            memcpy(&ll, data + offset + 2, 2);
            offset += 4;
            asw_lodo_add(g_registry_count - 1, (int)li, (int)ll);
            break;
        }

        case TAG_OBJS:
            asw_registry_add(ASW_REG_OBJS, offset - 4);
            expect_name = 1;
            in_object = 0;
            break;

        case TAG_OBJE:
            if (in_object && name_known) {
                name_known = 0;
                in_object = 0;
                expect_name = 1;
                memset(current_name, 0, sizeof(current_name));
            }
            break;

        case TAG_NAME: {
            offset = parse_name_tag(data, offset, file_size,
                                     current_name, sizeof(current_name));

            // Always parse inline data to advance offset correctly
            AOBModel model;
            float tmp_pos[3];
            int is_billboard = 0;
            int inline_alpha = 255;
            int after = parse_inline_mesh(data, offset, file_size, &model, tmp_pos,
                                          &is_billboard, &inline_alpha);
            if (g_asw_sum_on) { aob_sum_accum(&g_asw_sum, &model);   /* (1227) */
                if (getenv("HH_AOB_SUM_OBJ") && (model.vertex_count || model.index_count)) {
                    static int on = 0; uint32_t hp = 2166136261u;
                    int addb = getenv("HH_AOB_SUM_OBJ")[0] == '2';   /* 2: Abzug wieder addieren */
                    for (int i = 0; i < model.vertex_count; i++) { float w[3] = { model.vertices[i].x, model.vertices[i].y, model.vertices[i].z };
                        if (addb) { w[0] += tmp_pos[0]; w[1] += tmp_pos[1]; w[2] += tmp_pos[2]; }
                        const uint8_t *q = (const uint8_t *)w; for (int k = 0; k < 12; k++) { hp ^= q[k]; hp *= 16777619u; } }
                    printf("OBJ %d POIN %d %08x ECKEN %d '%s'\n", on++, model.vertex_count, hp, model.index_count, current_name);
                } }

            /* (395) Verschluckt dieser Aufruf Marken? Alles zwischen `offset`
             * und `after` hat der Hauptlauf nie gesehen. Zaehlen, was dort an
             * OBJS/OBJE steht -- und beim ersten Fall auch, WORAUF der
             * Vorwaertsscan am Anfang von parse_inline_mesh gelaufen ist. */
            {
                static int gap_probe = -1, reported = 0;
                if (gap_probe < 0) {
                    const char *e = getenv("HH_ASW_GAP");
                    gap_probe = (e && e[0] == '1') ? 1 : 0;
                }
                if (gap_probe) {
                    int swallowed_s = 0, swallowed_e = 0, first = -1;
                    for (int k = offset; k + 4 <= after && k + 4 <= file_size; k++) {
                        if (!memcmp(data + k, "OBJS", 4)) {
                            swallowed_s++; if (first < 0) first = k;
                        } else if (!memcmp(data + k, "OBJE", 4)) {
                            swallowed_e++; if (first < 0) first = k;
                        }
                    }
                    g_gap_calls++;
                    if (swallowed_s | swallowed_e) {
                        g_gap_bad++;
                        g_gap_lost_objs += swallowed_s;
                        if (reported < 4) {
                            reported++;
                            /* Denselben Vorwaertsscan noch einmal fahren, nur
                             * um zu sehen, wo er landet. */
                            int scan = offset;
                            while (scan + 4 <= file_size) {
                                uint32_t pp; memcpy(&pp, data + scan, 4);
                                if (is_mesh_subtag(pp)) break;
                                scan++;
                            }
                            fprintf(stderr,
                                "[asw] Luecke: '%s' 0x%x..0x%x (%d B) verschluckt "
                                "%d OBJS + %d OBJE, erste bei 0x%x; Vorwaertsscan "
                                "sprang %d B auf 0x%x (%.4s)\n",
                                current_name, offset, after, after - offset,
                                swallowed_s, swallowed_e, first,
                                scan - offset, scan,
                                (scan + 4 <= file_size) ? (const char *)(data + scan) : "----");
                        }
                    }
                }
            }

            if (expect_name && current_name[0]) {
                in_object = 1;
                expect_name = 0;
                name_known = 1;

                int has_geo = (model.vertex_count > 0);

                // If no inline geometry, try external AOB file
                if (!has_geo) {
                    char aob_path[512];
                    snprintf(aob_path, sizeof(aob_path),
                             "OBJECT\\%s.AOB", current_name);
                    g_prop_tries++;
                    if (aob_load_quiet(aob_path, &model) && model.vertex_count > 0)
                        has_geo = 1;
                    else
                        g_prop_missing++;
                }

                int has_pos = (tmp_pos[0] != 0 || tmp_pos[1] != 0 || tmp_pos[2] != 0);
                if (has_geo) {
                    GameObject *obj = objman_alloc(mgr);
                    if (obj) {
                        /* (408) Das Register kennt jetzt sein GameObject --
                         * ohne diese Zeile kann ein LODO-Verweis sein Ziel
                         * nicht finden. */
                        if (g_registry_count > 0)
                            g_registry[g_registry_count - 1].obj_index = mgr->count - 1;
                        strncpy(obj->name, current_name, sizeof(obj->name)-1);
                        obj->data_tag = TAG_OBJE;
                        obj->flags |= OBJ_FLAG_STATIC;
                        if (is_billboard && !getenv("HH_BB_OFF")) obj->flags |= OBJ_FLAG_BILLBOARD;
                        obj->asw_alpha = inline_alpha;
                        if (has_pos) obj_set_pos(obj, tmp_pos[0], tmp_pos[1], tmp_pos[2]);
                        aob_bind_textures(&model);
                        AOBModel *m = malloc(sizeof(AOBModel));
                        if (m) {
                            memcpy(m, &model, sizeof(AOBModel));
                            obj->aob_model = m;
                            obj->bounds[0] = tmp_pos[0];
                            obj->bounds[1] = tmp_pos[1];
                            obj->bounds[2] = tmp_pos[2];
                            obj->bounds[3] = m->radius;
                        }
                        // Try to auto-load matching animation (same path, .AOA/.AIA)
                        char anim_path[256];
                        snprintf(anim_path, sizeof(anim_path), "OBJECT\\%s.AOA", current_name);
                        strncpy(obj->aob_path, anim_path, sizeof(obj->aob_path)-1);
                        obj_play_anim(obj, anim_path, 0);
                        /* Und die dritte Klammerart, der Vertex-Morph
                         * (todo.md 548): genau hier haengen die Palmen,
                         * Fahnen und Banderolen des Levels. */
                        {
                            char morph_path[256];
                            snprintf(morph_path, sizeof(morph_path),
                                     "OBJECT\\%s.AOB", current_name);
                            morph_anim_attach(obj, morph_path);
                        }
                        if (!obj->anim) {
                            snprintf(anim_path, sizeof(anim_path), "OBJECT\\%s.AIA", current_name);
                            obj_play_anim(obj, anim_path, 0);
                        }
                        if (obj->anim && getenv("HH_AUTO_ANIM_TRACE"))
                            fprintf(stderr, "[auto-anim] asw '%s' <- %s\n", obj->name, anim_path);
                        if (obj->anim)
                            obj->flags &= ~OBJ_FLAG_STATIC; // animated: allow per-frame updates
                        objects_created++;
                    }
                } else {
                    GameObject *obj = objman_alloc(mgr);
                    if (obj) {
                        /* (408) Das Register kennt jetzt sein GameObject --
                         * ohne diese Zeile kann ein LODO-Verweis sein Ziel
                         * nicht finden. */
                        if (g_registry_count > 0)
                            g_registry[g_registry_count - 1].obj_index = mgr->count - 1;
                        strncpy(obj->name, current_name, sizeof(obj->name)-1);
                        obj->data_tag = TAG_OBJE;
                        obj->flags |= OBJ_FLAG_STATIC;
                        if (is_billboard && !getenv("HH_BB_OFF")) obj->flags |= OBJ_FLAG_BILLBOARD;
                        obj->asw_alpha = inline_alpha;
                        if (has_pos) obj_set_pos(obj, tmp_pos[0], tmp_pos[1], tmp_pos[2]);
                        objects_created++;
                    }
                }
            }

            // Advance past the inline data
            if (after > offset) {
                if (after - offset > 100000)
                    fprintf(stderr, "[asw] BIG ADVANCE: name='%s' offset %d -> %d (%d bytes)\n",
                            current_name, offset, after, after - offset);
                offset = after;
            }
            memset(current_name, 0, sizeof(current_name));
            name_known = 0;
            break;
        }

        case TAG_3DTM:
            offset += 48;
            break;

        case TAG_BSPG: {
            // BSPG: collision polygon array (FUN_8c0bbaa0).
            // u16 poly_count, then per-polygon: object/shadow/dynamic ref lists,
            // sub-polygons with XYZ vertex data (3×f32 per vertex).
            // bspg_parse() returns the exact byte count consumed.
            asw_clear_bspg();
            int used = bspg_parse(data + offset, file_size - offset, &g_bspg);
            {   /* (1218) HH_BSPG_DUMP=<file>: per collision polygon its sub-polygon
                 * count, vertex count and an FNV-1a hash over the raw float bits */
                const char *dp = getenv("HH_BSPG_DUMP");
                FILE *df = dp ? fopen(dp, "a") : NULL;
                if (df) {
                    fprintf(df, "%s off %d ende %d polygone %d\n", path, offset, used > 0 ? offset + used : -1, g_bspg.coll_poly_count);
                    for (int k = 0; k < g_bspg.coll_poly_count; k++) {
                        const BspgCollPoly *cp = &g_bspg.coll_polys[k];
                        uint32_t h = 2166136261u; long nv = 0;
                        for (int sp = 0; sp < cp->n_sub_polys; sp++) {
                            const BspgSubPoly *su = &cp->sub_polys[sp];
                            nv += su->vert_count;
                            for (int q = 0; q < su->vert_count * 3; q++) {
                                uint32_t b; memcpy(&b, &su->verts[q], 4);
                                for (int y = 0; y < 4; y++) { h ^= (b >> (8 * y)) & 0xffu; h *= 16777619u; }
                            }
                        }
                        fprintf(df, " %d %ld %08x\n", cp->n_sub_polys, nv, h);
                    }
                    fclose(df);
                }
            }
            if (used > 0)
                offset += used;
            else
                offset += 2;
            break;
        }

        case TAG_BSPT: {
            // BSPT: BSP split planes (FUN_8c0bc1ac).
            // u16 plane_count + plane_count × 22-byte entries (5×u32 + u16 from file).
            if (offset + 2 > file_size) break;
            uint16_t plane_count;
            memcpy(&plane_count, data + offset, 2);
            offset += 2;
            int plane_bytes = (int)plane_count * 22;
            if (plane_count > 0 && plane_count < 8192 &&
                offset + plane_bytes <= file_size) {
                fprintf(stderr, "[asw] BSPT: %u planes (%d bytes)\n",
                        plane_count, plane_bytes);
                free(s_cell_node);
                s_cell_node = (CellNode *)calloc(plane_count, sizeof(CellNode));
                s_cell_nodes = s_cell_node ? plane_count : 0;
                for (int k = 0; k < s_cell_nodes; k++) {
                    memcpy(s_cell_node[k].p, data + offset + k * 22, 16);
                    memcpy(&s_cell_node[k].front, data + offset + k * 22 + 16, 6);
                }
                offset += plane_bytes;
            }
            break;
        }

        case TAG_GBSP: {
            const int gbsp_start = offset;   /* (1217) for HH_GBSP_DUMP */
            // GBSP: DFS-serialized BSP tree (FUN_8c0bc3c0 + FUN_8c0bc294).
            // u16 node_count, then DFS traversal:
            //   each node: u16 flag at struct+0xc
            //     0xFFFF = internal: 3×u32 (data_a/b/c) + u16 left + u16 right, recurse
            //     else   = leaf: count×u16 polygon refs (into BSPG array)
            // Sentinel child index = node_count-1 (no-child marker).
            // After DFS: u16 count2 + count2×10 bytes.
            if (offset + 2 > file_size) break;
            uint16_t node_count;
            memcpy(&node_count, data + offset, 2); offset += 2;
            uint16_t sentinel = (uint16_t)(node_count - 1);
            int nodes_consumed = 0;
            // Dynamically allocated stack (node_count can exceed 50000 for large levels)
            int *gbsp_stack = (int *)malloc((size_t)node_count * sizeof(int));
            int sp = 0;
            free(g_gbsp_nodes); free(g_gbsp_refs); g_gbsp_version++;
            g_gbsp_nodes = (GbspNode *)calloc(node_count ? node_count : 1, sizeof(GbspNode));
            g_gbsp_node_count = node_count; g_gbsp_refs = NULL; g_gbsp_ref_count = 0;
            /* (1407) FUN_8c0bc3c0: `node[count-1] + 0xc = 0` VOR dem Einlesen --
             * der Waechterplatz, auf den jedes "kein Kind" zeigt, ist ein LEERES
             * BLATT (kein Boden). Genullt durch calloc war er ein innerer Knoten
             * mit Ebene 0 und Kindern 0/0, also ein Rueckweg zur Wurzel: der
             * Radprofil-Abstieg (FUN_8c078de0, ohne Tiefengrenze im ROM) lief
             * dort im Kreis und fror das Spiel ein (S14_AP_OUT Zone 161).
             * HH_GBSP_SENTINEL_OLD=1 = alter Zustand. */
            if (g_gbsp_nodes && node_count > 0) {
                const char *so = getenv("HH_GBSP_SENTINEL_OLD");
                if (!(so && so[0] == '1')) { g_gbsp_nodes[node_count - 1].leaf = 1; g_gbsp_nodes[node_count - 1].count = 0; }
            }
            int ref_cap = 0;
            if (gbsp_stack) {
                gbsp_stack[sp++] = 0; // root node
                while (sp > 0 && nodes_consumed < (int)node_count) {
                    int cur = gbsp_stack[--sp];   /* (1271) the node's array index */
                    GbspNode *gn = (g_gbsp_nodes && cur >= 0 && cur < (int)node_count) ? &g_gbsp_nodes[cur] : NULL;
                    if (offset + 2 > file_size) goto gbsp_done;
                    uint16_t flag;
                    memcpy(&flag, data + offset, 2); offset += 2;
                    nodes_consumed++;
                    if (flag == 0xFFFF) {
                        // Internal: data_a(4) + data_b(4) + data_c(4) + left(2) + right(2)
                        if (offset + 16 > file_size) goto gbsp_done;
                        uint16_t left, right;
                        memcpy(&left,  data + offset + 12, 2);
                        memcpy(&right, data + offset + 14, 2);
                        if (gn) { memcpy(gn->p, data + offset, 12); gn->left = left; gn->right = right; gn->leaf = 0; }
                        offset += 16;
                        if (right != sentinel) gbsp_stack[sp++] = right;
                        if (left  != sentinel) gbsp_stack[sp++] = left;
                    } else {
                        // Leaf: flag = polygon count, then flag×u16 polygon refs
                        int poly_bytes = (int)flag * 2;
                        if (offset + poly_bytes > file_size) goto gbsp_done;
                        if (gn) {
                            if (g_gbsp_ref_count + (int)flag > ref_cap) {
                                ref_cap = (g_gbsp_ref_count + (int)flag) * 2 + 64;
                                uint16_t *nr = (uint16_t *)realloc(g_gbsp_refs, (size_t)ref_cap * sizeof(uint16_t));
                                if (!nr) goto gbsp_done;
                                g_gbsp_refs = nr;
                            }
                            memcpy(g_gbsp_refs + g_gbsp_ref_count, data + offset, poly_bytes);
                            gn->leaf = 1; gn->start = g_gbsp_ref_count; gn->count = flag;
                            g_gbsp_ref_count += flag;
                        }
                        offset += poly_bytes;
                    }
                }
            }
gbsp_done:
            free(gbsp_stack);
            /* Hinter dem Baum steht die BODENDREIECKSLISTE: u16 Anzahl,
             * dann Anzahl x 10 Bytes. Bis 2026-08-26 hat dieser Lader sie
             * nur uebersprungen; sie ist aber die Quelle, aus der die DC
             * Bodenhoehe UND Untergrundart nimmt (FUN_8c077d9c, siehe
             * GbspGroundTri in asw_loader.h). */
            if (offset + 2 <= file_size) {
                uint16_t count2;
                memcpy(&count2, data + offset, 2); offset += 2;
                int tail_bytes = (int)count2 * 10;
                if (offset + tail_bytes <= file_size) {
                    if (count2 > 0) {
                        g_ground_tris = (GbspGroundTri *)
                            calloc((size_t)count2, sizeof(GbspGroundTri));
                        if (g_ground_tris) {
                            for (int k = 0; k < (int)count2; k++) {
                                const uint8_t *r = data + offset + k * 10;
                                GbspGroundTri *t = &g_ground_tris[k];
                                memcpy(&t->obj_index, r + 0, 2);
                                memcpy(&t->v[0],      r + 2, 2);
                                memcpy(&t->v[1],      r + 4, 2);
                                memcpy(&t->v[2],      r + 6, 2);
                                memcpy(&t->surface,   r + 8, 2);
                            }
                            g_ground_count = (int)count2;
                        }
                    }
                    offset += tail_bytes;
                }
            }
            {   /* (1217) HH_GBSP_DUMP=<file>: start/end offset, node count and the
                 * ground list, for recomp/bench */
                const char *dp = getenv("HH_GBSP_DUMP");
                FILE *df = dp ? fopen(dp, "a") : NULL;
                if (df) {
                    fprintf(df, "%s off %d ende %d knoten %u dreiecke %d\n", path, gbsp_start, offset, node_count, g_ground_count);
                    for (int k = 0; k < g_ground_count; k++)
                        fprintf(df, " %u %u %u %u %u\n", g_ground_tris[k].obj_index, g_ground_tris[k].v[0],
                                g_ground_tris[k].v[1], g_ground_tris[k].v[2], g_ground_tris[k].surface);
                    fclose(df);
                }
            }
            {
                /* Die Verteilung mitdrucken, nicht nur die Zahl: sie ist die
                 * einzige Stelle, an der auffaellt, wenn der Baumlauf davor
                 * schiefgegangen ist und die Liste an der falschen Stelle
                 * beginnt -- dann streuen die Werte ueber den ganzen
                 * u16-Bereich statt ueber 0..9. */
                unsigned hist[16] = {0}, other = 0;
                for (int k = 0; k < g_ground_count; k++) {
                    uint16_t sf = g_ground_tris[k].surface;
                    if (sf < 16) hist[sf]++; else other++;
                }
                fprintf(stderr, "[asw] GBSP: %u nodes, %d Bodendreiecke, Untergrund",
                        node_count, g_ground_count);
                for (int m = 0; m < 16; m++)
                    if (hist[m]) fprintf(stderr, " %d=%u", m, hist[m]);
                if (other) fprintf(stderr, "  ausserhalb 0..15: %u", other);
                fprintf(stderr, "\n");

            }
            break;
        }

        case TAG_INMA: {
            g_inma_seen++;   /* (426) Gegenzahl zum Bytescan */
            /* INMA environmental prop: INMA(0) → NAME → RADI(4) → BBOX(24) → ALPA(1) → MATR(48).
               MATR is a 3×4 row-major world transform (rotation+scale+translation).
               Store the full matrix so obj_render can apply correct rotation at render time. */
            char prop_name[128] = {0};
            float prop_matr[12] = {1,0,0,0, 0,1,0,0, 0,0,1,0};
            int got_matr = 0;

            int inma_start = offset;
            int sp = asw_read_prop_header(data, offset, file_size,
                                          prop_name, sizeof(prop_name),
                                          prop_matr, &got_matr);
            offset = sp;
            if (!(prop_name[0] && got_matr)) {
                g_inma_nogate++;
                if (!prop_name[0]) g_inma_noname++;
                if (!got_matr)     g_inma_nomatr++;
                /* Welche Marke hat den Unterschilder-Lauf gestoppt? */
                if (getenv("HH_ASW_INMA_DBG") && g_inma_nogate <= 6)
                    fprintf(stderr, "[inma] Block bei 0x%x: Name %s, MATR %s, "
                                    "Lauf endete bei 0x%x auf '%.4s'\n",
                            inma_start, prop_name[0] ? prop_name : "(leer)",
                            got_matr ? "ja" : "nein", sp,
                            (sp + 4 <= file_size) ? (const char *)(data + sp) : "----");
            }
            if (prop_name[0] && got_matr) {
                AOBModel model;
                memset(&model, 0, sizeof(model));
                /* (425) `INMA`-Saetze tragen ihre Geometrie SELBST -- gemessen
                 * ueber drei Level: 4 von 4, 7 von 7, 203 von 203 haben hinter
                 * dem `MATR` ein `SURF` und ein `POIN`, waehrend `INOB` in
                 * 0 von 12, 0 von 33, 0 von 1302 eines hat. Der Port las das
                 * nie und suchte stattdessen `OBJECT\<NAME>.AOB` -- 7599-mal
                 * vergeblich (406). Jetzt wird zuerst der Strom gelesen; der
                 * Dateiname bleibt nur als Rueckfall stehen.
                 * `HH_ASW_INMA_GEO=0` schaltet das ab. */
                int loaded = 0;
                static int inma_geo = -1;
                if (inma_geo < 0) {
                    const char *e = getenv("HH_ASW_INMA_GEO");
                    inma_geo = (e && e[0] == '0') ? 0 : 1;
                }
                if (inma_geo) {
                    float tmp_pos[3]; int bb = 0, ia = 255;
                    int after = parse_inline_mesh(data, offset, file_size,
                                                  &model, tmp_pos, &bb, &ia);
                    if (g_asw_sum_on) { aob_sum_accum(&g_asw_sum, &model);   /* (1227) */
                        if (getenv("HH_AOB_SUM_OBJ") && (model.vertex_count || model.index_count)) {
                            uint32_t hp = 2166136261u;
                            for (int i = 0; i < model.vertex_count; i++) { const uint8_t *q = (const uint8_t *)&model.vertices[i]; for (int k = 0; k < 12; k++) { hp ^= q[k]; hp *= 16777619u; } }
                            printf("OBJ i POIN %d %08x ECKEN %d 'INMA %s'\n", model.vertex_count, hp, model.index_count, prop_name);
                        } }
                    if (model.vertex_count > 0) {
                        loaded = 1;
                        g_inma_inline++;
                        offset = after;
                    } else {
                        /* (426) Warum kein Vertex? Die Marke ausdrucken, an
                         * der der Inline-Leser ansetzt, und die davor. */
                        g_inma_empty++;
                        if (getenv("HH_ASW_INMA_DBG") && g_inma_empty <= 6)
                            fprintf(stderr, "[inma] '%s' bei 0x%x: dort steht "
                                            "'%.4s', davor '%.4s', Leser endete "
                                            "bei 0x%x\n",
                                    prop_name, offset,
                                    (offset + 4 <= file_size) ? (const char *)(data + offset) : "----",
                                    (offset >= 4) ? (const char *)(data + offset - 4) : "----",
                                    after);
                        memset(&model, 0, sizeof(model));
                    }
                }
                char aob_path[512];
                snprintf(aob_path, sizeof(aob_path), "OBJECT\\%s.AOB", prop_name);
                if (!loaded)
                    loaded = aob_load_quiet(aob_path, &model) && model.vertex_count > 0;
                g_prop_tries++; if (!loaded) g_prop_missing++;

                GameObject *obj = objman_alloc(mgr);
                if (obj) {
                    if (g_registry_count > 0)
                        g_registry[g_registry_count - 1].obj_index = mgr->count - 1;
                    strncpy(obj->name, prop_name, sizeof(obj->name)-1);
                    obj->data_tag = TAG_INMA;
                    obj->flags |= OBJ_FLAG_STATIC | OBJ_FLAG_USE_WORLD_MATRIX;
                    memcpy(obj->world_matrix, prop_matr, sizeof(prop_matr)); asw_matr_fix(obj->world_matrix);
                    /* (658) HH_MIRROR_CENSUS=1: placements whose 3x3 has a
                     * negative determinant are MIRRORED instances -- the
                     * candidates for the mirrored "NO PARKING" of (657). */
                    {
                        static int census = -1;
                        if (census < 0) census = getenv("HH_MIRROR_CENSUS") ? 1 : 0;
                        if (census) {
                            const float *m = prop_matr;
                            float det = m[0]*(m[5]*m[10]-m[6]*m[9]) - m[1]*(m[4]*m[10]-m[6]*m[8]) + m[2]*(m[4]*m[9]-m[5]*m[8]);
                            fprintf(stderr, "[mirror] '%s' det %.3f%s\n", prop_name, det, det < 0 ? "  <-- MIRRORED" : "");
                        }
                    }
                    /* also fill pos for bounding-sphere / O-key markers */
                    obj->pos[0] = prop_matr[3];
                    obj->pos[1] = prop_matr[7];
                    obj->pos[2] = prop_matr[11];
                    obj->bounds[0] = prop_matr[3];
                    obj->bounds[1] = prop_matr[7];
                    obj->bounds[2] = prop_matr[11];
                    if (loaded) {
                        aob_bind_textures(&model);
                        AOBModel *mp = malloc(sizeof(AOBModel));
                        if (mp) {
                            memcpy(mp, &model, sizeof(AOBModel));
                            obj->aob_model = mp;
                            obj->bounds[3] = model.radius;
                            morph_anim_attach(obj, aob_path);
                        }
                    }
                    objects_created++;
                }
            }
            break;
        }

        case TAG_INOB: {
            /* INOB: u16 byte-count prefix + INMA-style sub-tag entry within that range.
               62% of blocks start with NAME → parse as NAME→RADI(4)→BBOX(24)→ALPA(1)→MATR(48).
               A separate minority start with LODO(u16+u16 lod_index, 8 bytes total incl. the
               tag) directly followed by NAME -- ground-truthed 2026-07-15 (see todo.md's
               "Known Issues" LOD-object investigation): treated the same as the NAME-first case
               once the LODO tag+payload is skipped, since the following NAME/RADI/BBOX/ALPA/
               MATR sequence is identical. This does NOT resolve LOD-tier objects that have no
               own POIN geometry (a separate, harder, still-open question -- see todo.md) --
               it only stops silently dropping the name/transform data for this block shape.
               LODM/other variants are skipped but still consume byte_count bytes. */
            if (offset + 2 > file_size) break;
            uint16_t inob_size;
            memcpy(&inob_size, data + offset, 2); offset += 2;
            int inob_end = offset + (int)inob_size;
            if (inob_end > file_size) inob_end = file_size;

            /* (395) `inob_size` ist KEINE Bytezahl. ROM-Beleg: `FUN_8c0bade4`
             * Fall 1 (INOB ist Eintrag 1 der 27er-Tabelle bei 0x8c13d8c4) liest
             * genau `fread(dst, 2, 1, f)`, setzt zwei Flaggen und laeuft in
             * DERSELBEN Tag-Schleife weiter -- kein laengenbehafteter Block.
             * Die Unterschilder (NAME/RADI/BBOX/ALPA/MATR) und das schliessende
             * OBJE stehen also im gewoehnlichen Strom.
             * Gegenprobe an E2_GASSTATION.ASW: von 12 INOB landet die u16 als
             * Bytezahl gelesen **0-mal** auf einem bekannten Tag, waehrend
             * NAME **12-mal** direkt bei INOB+6 steht.
             * Folge des alten Sprungs auf `inob_end`: der Lauf uebersprang das
             * eigene OBJE und die naechste OBJS-Marke.
             * HH_ASW_INOB=0 stellt das alte Verhalten zum Vergleich her. */
            static int inob_rom = -1;
            if (inob_rom < 0) {
                const char *e = getenv("HH_ASW_INOB");
                inob_rom = (e && e[0] == '0') ? 0 : 1;
            }
            int inob_bound  = inob_rom ? file_size : inob_end;
            int inob_resume = offset;

            /* (2058) `>= 4` came from reading the u16 as a byte count.  It is the
             * template's register index (1619), so every instance of objects 0..3
             * was dropped -- VRRANGE08's whole left wall of light strips.
             * HH_INOB_LOW_OLD=1 = alt. */
            if ((inob_size >= 4 || (inob_rom && !getenv("HH_INOB_LOW_OLD"))) && offset + 4 <= inob_bound) {
                char prop_name[128] = {0};
                float prop_matr[12] = {1,0,0,0, 0,1,0,0, 0,0,1,0};
                int got_matr = 0;
                int sp = asw_read_prop_header(data, offset, inob_bound,
                                              prop_name, sizeof(prop_name),
                                              prop_matr, &got_matr);
                g_inob_seen++;
                if (!prop_name[0]) g_inob_nogate++;
                if (sp > inob_resume) inob_resume = sp;
                if (prop_name[0]) {
                    inob_resume = sp;

                    if (prop_name[0] && got_matr) {
                        AOBModel model;
                        memset(&model, 0, sizeof(model));
                        char aob_path[512];
                        snprintf(aob_path, sizeof(aob_path), "OBJECT\\%s.AOB", prop_name);
                        int loaded = aob_load_quiet(aob_path, &model) && model.vertex_count > 0;
                        g_prop_tries++; if (!loaded) g_prop_missing++;

                        GameObject *obj = objman_alloc(mgr);
                        if (obj) {
                            if (g_registry_count > 0)
                                g_registry[g_registry_count - 1].obj_index = mgr->count - 1;
                            strncpy(obj->name, prop_name, sizeof(obj->name)-1);
                            obj->data_tag = TAG_INOB;
                            if (g_inob_ref_n < 8192) { g_inob_ref_obj[g_inob_ref_n] = mgr->count - 1; g_inob_ref_val[g_inob_ref_n++] = inob_size; }
                            obj->flags |= OBJ_FLAG_STATIC | OBJ_FLAG_USE_WORLD_MATRIX;
                            memcpy(obj->world_matrix, prop_matr, sizeof(prop_matr)); asw_matr_fix(obj->world_matrix);
                            obj->pos[0] = prop_matr[3];
                            obj->pos[1] = prop_matr[7];
                            obj->pos[2] = prop_matr[11];
                            obj->bounds[0] = prop_matr[3];
                            obj->bounds[1] = prop_matr[7];
                            obj->bounds[2] = prop_matr[11];
                            if (loaded) {
                                aob_bind_textures(&model);
                                AOBModel *mp = malloc(sizeof(AOBModel));
                                if (mp) {
                                    memcpy(mp, &model, sizeof(AOBModel));
                                    obj->aob_model = mp;
                                    obj->bounds[3] = model.radius;
                                }
                            }
                            objects_created++;
                        }
                    }
                }
            }
            offset = inob_rom ? inob_resume : inob_end;
            break;
        }

        case TAG_HPL_:
            // 4-byte FourCC followed by a 2-byte u16 payload -- confirmed always
            // 0 across every real file in the corpus (unlike WROA below).
            if (offset + 2 <= file_size)
                offset += 2;
            break;

        case TAG_WROA:
            // WROA itself is just a u16 road-node count (FUN_8c0ba7ac's sibling
            // FUN_8c0bc854 case 10) -- the real per-node payload arrives as
            // separate, repeated "ROAS" top-level tags immediately following
            // (one per node), NOT nested inside WROA's own bytes. This 2-byte
            // skip is correct for WROA's own tag. WROA marks the start of a
            // fresh road-network section, so clear any previous g_roas data
            // here (mirroring asw_clear_bspg()'s per-section-start pattern).
            asw_clear_roas();
            if (offset + 2 <= file_size)
                offset += 2;
            break;

        case TAG_ROAS: {
            // ROAS: one road-node record (FUN_8c0ba8d8), ground-truthed
            // 2026-07-20 via manual SH4 register-argument tracing (no
            // Capstone available) -- see asw_loader.h's RoasNode comment for
            // the full byte layout and todo.md's road-network Follow-ups
            // 4-10 for the derivation. Verified byte-exact against all 578
            // real nodes across all 18 real WROA-bearing files (zero parse
            // failures). Before this case existed, ROAS fell through to the
            // generic resync scanner (same failure class BSPX had for WSND
            // above), silently corrupting/skipping real subsequent data in
            // every WROA-bearing level.
            int used = roas_parse_node(data + offset, file_size - offset, &g_roas);
            {   /* (1219) HH_ROAS_DUMP=<file>: raw header, points (count + FNV-1a over
                 * the float bits), 2BOX -- for recomp/bench */
                const char *dp = getenv("HH_ROAS_DUMP");
                FILE *df = (dp && used > 0 && g_roas.node_count > 0) ? fopen(dp, "a") : NULL;
                if (df) {
                    const RoasNode *rn = &g_roas.nodes[g_roas.node_count - 1];
                    uint32_t h = 2166136261u;
                    for (int q = 0; q < rn->point_count * 3; q++) {
                        uint32_t b; memcpy(&b, &rn->points[q], 4);
                        for (int y = 0; y < 4; y++) { h ^= (b >> (8 * y)) & 0xffu; h *= 16777619u; }
                    }
                    fprintf(df, "%s off %d ende %d punkte %d hash %08x box %d %.9g %.9g %.9g %.9g kopf", path, offset, offset + used,
                            rn->point_count, h, rn->has_bbox, rn->bbox[0], rn->bbox[1], rn->bbox[2], rn->bbox[3]);
                    for (int q = 0; q < 29; q++) fprintf(df, " %u", rn->header[q]);
                    fprintf(df, "\n");
                    fclose(df);
                }
            }
            if (used > 0)
                offset += used;
            else
                offset += 2;
            break;
        }

        case TAG_TL2W:
        case TAG_TL3W:
        case TAG_TL4W: {
            // TL2W/TL3W/TL4W: 2/3/4-way junction lane-connectivity records
            // (FUN_8c0ba718 dispatching to FUN_8c0ba5b8 per lane), ground-
            // truthed 2026-07-20 alongside ROAS above. Real per-lane payload
            // is simple and byte-exact: u32 element_count, then
            // element_count x u16 values (the exact 3-way internal split
            // FUN_8c0ba5b8's decompile suggests isn't needed to skip
            // correctly -- the raw u32 count directly gives the total byte
            // span). CRITICAL: in real files, TL2W/TL3W/TL4W always precede
            // WROA (confirmed in BEACHAREA/FACTORYAREA*), and WROA is NOT
            // one of the generic resync scanner's recognized landing tags
            // either -- meaning before this case existed, an unhandled
            // TL2W/TL3W/TL4W would silently corrupt/skip the ENTIRE
            // following WROA/ROAS road-network section too, making the
            // ROAS fix above unreachable in exactly the files that most
            // need it. Verified byte-exact against all 14 real occurrences
            // in the corpus (BEACHAREA/FACTORYAREA*, zero parse failures).
            int lane_count = (tag == TAG_TL2W) ? 2 : (tag == TAG_TL3W) ? 3 : 4;
            int pos = offset;
            int ok = 1;
            int grp = lane_count - 2;
            AswTlGroup tlg; memset(&tlg, 0, sizeof tlg); tlg.ndir = lane_count;
            for (int lane = 0; lane < lane_count; lane++) {
                if (pos + 4 > file_size) { ok = 0; break; }
                uint32_t elem_count;
                memcpy(&elem_count, data + pos, 4);
                int lane_bytes = 4 + (int)elem_count * 2;
                if (pos + lane_bytes > file_size) { ok = 0; break; }
                {   /* (1203) FUN_8c0ba5b8: count/3 per colour, red, yellow, green */
                    int k = (int)elem_count / 3, kk = k < ASW_TL_MAX_LAMPS ? k : ASW_TL_MAX_LAMPS;
                    tlg.n[lane] = kk;
                    for (int col = 0; col < 3; col++)
                        for (int q = 0; q < kk; q++)
                            memcpy(&tlg.lamp[lane][col][q], data + pos + 4 + 2 * (col * k + q), 2);
                }
                pos += lane_bytes;
            }
            if (ok) { s_tl[grp] = tlg; s_tl_have[grp] = 1; }
            {   /* (1215) HH_TL_DUMP=<file>: the parsed lamp lists, for recomp/bench */
                const char *dp = getenv("HH_TL_DUMP");
                FILE *df = (ok && dp) ? fopen(dp, "a") : NULL;
                if (df) {
                    fprintf(df, "%s off %d gruppe %d richtungen %d\n", path, offset, grp, tlg.ndir);
                    for (int dd = 0; dd < tlg.ndir; dd++) {
                        fprintf(df, " r%d n %d", dd, tlg.n[dd]);
                        for (int col = 0; col < 3; col++) { fprintf(df, " |"); for (int q = 0; q < tlg.n[dd]; q++) fprintf(df, " %u", tlg.lamp[dd][col][q]); }
                        fprintf(df, "\n");
                    }
                    fclose(df);
                }
            }
            offset = ok ? pos : offset;
            break;
        }

        case TAG_BSPX: {
            // BSPX: a named cross-reference list into the shared static-object
            // array (FUN_8c0bc0f8), ground-truthed 2026-07-20: u16 count, then
            // count x u16 indices into the same object table `_DAT_8c2d3030`
            // populated by TAG_OBJE. Confirmed byte-exact against all 18 real
            // occurrences in the corpus -- every single one is immediately
            // followed by a real "WSND" tag. Before this case existed, BSPX
            // fell through to the generic resync scanner, which does NOT
            // include WSND in its target-tag list -- silently skipping past
            // (losing) every level's real positional-audio WSND section
            // whenever BSPX preceded it. This case exists purely to consume
            // the payload correctly; the indices themselves aren't used yet
            // (their exact semantic role -- e.g. "objects belonging to this
            // BSP region" -- isn't confirmed).
            if (offset + 2 > file_size) break;
            uint16_t bspx_count;
            memcpy(&bspx_count, data + offset, 2);
            int bspx_bytes = 2 + (int)bspx_count * 2;
            if (offset + bspx_bytes <= file_size)
                offset += bspx_bytes;
            break;
        }

        case TAG_WPED: {
            // WPED: pedestrian-path data (FUN_8c0ba7ac) -- ground-truthed
            // 2026-07-20, see asw_loader.h's WpedPath/WpedData comment for the
            // full byte layout. Real, non-trivial payload in at least 7 real
            // levels (BEACHAREA/FACTORYAREA*) -- previously treated as an
            // always-empty 2-byte marker, silently dropping this data.
            asw_clear_wped();
            int used = wped_parse(data + offset, file_size - offset, &g_wped);
            if (used > 0) {
                offset += used;
                if (g_wped.path_count > 0) {
                    int total_points = 0;
                    for (int wi = 0; wi < g_wped.path_count; wi++)
                        total_points += g_wped.paths[wi].point_count;
                    fprintf(stderr, "[asw] WPED: %d pedestrian paths, %d total points\n",
                            g_wped.path_count, total_points);
                }
            } else {
                offset += 2;
            }
            break;
        }

        case TAG_GNDO:
            break;

        case TAG_EEOF:
            fprintf(stderr, "[asw] TAG_EEOF at offset %d (tag %c%c%c%c)\n", offset,
                    data[offset-4], data[offset-3], data[offset-2], data[offset-1]);
            goto done;
        case TAG_EOF_:
            fprintf(stderr, "[asw] TAG_EOF_ at offset %d\n", offset);
            goto done;
        case TAG_DATA:
            fprintf(stderr, "[asw] TAG_DATA at offset %d\n", offset);
            goto done;

        default:
            /* (395) Wo faengt ein Blindlauf an? Aufeinanderfolgende
             * `default`-Treffer bilden eine Strecke, auf der die Schleife in
             * 4-Byte-Schritten ueber Nutzdaten laeuft und jede Marke
             * verfehlt, die nicht zufaellig auf ihrem Raster liegt.
             * HH_ASW_GRIND=<n> druckt jede Strecke ab n Schritten. */
            {
                static int gmin = -1;
                static int gstart = -1, glen = 0, gprev = -1;
                if (gmin < 0) {
                    const char *e = getenv("HH_ASW_GRIND");
                    gmin = (e && *e) ? atoi(e) : 0;
                }
                if (gmin > 0) {
                    int here = offset - 4;
                    if (here == gprev + 4) {
                        glen++;
                    } else {
                        if (glen >= gmin)
                            fprintf(stderr, "[asw] Blindlauf: 0x%x .. 0x%x "
                                            "(%d Schritte, %d B)\n",
                                    gstart, gprev + 4, glen, glen * 4);
                        gstart = here; glen = 1;
                    }
                    gprev = here;
                }
            }
            if (expect_name && !name_known && !in_object) {
                // Metadata between OBJS/OBJE and the next NAME tag has
                // variable size (e.g. "LODM"+3 floats = 22 bytes, "LODE"+u32 = 8 bytes).
                // Scan byte-by-byte to avoid misalignment.
                while (offset + 4 <= file_size) {
                    uint32_t look;
                    memcpy(&look, data + offset, 4);
                    if (look == TAG_NAME || look == TAG_OBJS ||
                        look == TAG_BSPG || look == TAG_EEOF || look == TAG_EOF_) {
                        break;
                    }
                    offset++;
                }
            }
            break;
        }
    }

done:
    if (lod_cull_from_file(mgr) < 0)
        lod_cull_pass(mgr, lod_start);
    if (g_gap_calls) {
        int bs = 0;
        for (int k = 0; k + 4 <= file_size; k++)
            if (!memcmp(data + k, "OBJS", 4)) bs++;
        fprintf(stderr, "[asw] Luecken gesamt: %d von %d Inline-Bloecken "
                        "verschluckten Marken, zusammen %d OBJS; Register %d + "
                        "verschluckt %d = %d, Bytestrom %d\n",
                g_gap_bad, g_gap_calls, g_gap_lost_objs, g_reg_objs,
                g_gap_lost_objs, g_reg_objs + g_gap_lost_objs, bs);
    }
    /* (398) Selbsttest der Farbbank: HH_COLA_SELFTEST=<stufe> wendet die
     * Zeile an und druckt WERTE -- die Farbe vorher, die erwartete Farbe
     * aus der Bank und die Farbe nachher. Drei Zahlen, die sich
     * widersprechen koennen; ein blosses "ok" koennte das nicht. */
    {
        const char *e = getenv("HH_COLA_SELFTEST");
        if (e && *e) {
            int want = atoi(e);
            ObjectManager *m2 = objman_get_global();
            AOBModel *pick = NULL;
            for (int i = 0; m2 && i < m2->count && !pick; i++) {
                GameObject *o = objman_get(m2, i);
                if (o && o->aob_model && o->aob_model->cola_rows &&
                    o->aob_model->argb_slots)
                    pick = o->aob_model;
            }
            /* Wo stehen die Objekte mit Farbbank ueberhaupt? Ohne diese
             * Zahlen ist jede Kameraposition fuer ein Vergleichsbild
             * geraten. */
            {
                float lo[3] = {0,0,0}, hi[3] = {0,0,0}, sum[3] = {0,0,0};
                int n = 0;
                for (int i = 0; m2 && i < m2->count; i++) {
                    GameObject *o = objman_get(m2, i);
                    if (!o || !o->aob_model || !o->aob_model->cola_rows) continue;
                    for (int k = 0; k < 3; k++) {
                        if (!n) { lo[k] = hi[k] = o->pos[k]; }
                        else {
                            if (o->pos[k] < lo[k]) lo[k] = o->pos[k];
                            if (o->pos[k] > hi[k]) hi[k] = o->pos[k];
                        }
                        sum[k] += o->pos[k];
                    }
                    n++;
                }
                /* Welche Objekte AENDERN sich bei dieser Stufe ueberhaupt?
                 * Die Huelle aller Bank-Traeger sagt das nicht -- eine
                 * Kamera auf ihren Schwerpunkt kann ins Leere zeigen (genau
                 * das ist beim ersten Versuch passiert: 0,04 % Bildunterschied).
                 * Also die drei mit den meisten geaenderten Farbplaetzen
                 * ausdrucken, mitsamt Position. */
                {
                    int best[3] = {-1,-1,-1}, bestn[3] = {0,0,0};
                    for (int i = 0; m2 && i < m2->count; i++) {
                        GameObject *o = objman_get(m2, i);
                        if (!o || !o->aob_model) continue;
                        AOBModel *mm = o->aob_model;
                        if (!mm->cola_rows || !mm->argb_slots) continue;
                        int row = want + 1;
                        if (row < 0) row = 0;
                        if (row >= mm->cola_states) row = mm->cola_states - 1;
                        int ch = 0;
                        for (int k = 0; k < mm->cola_width; k++) {
                            int vi = mm->argb_slots[k];
                            if (vi < 0 || vi >= AOB_MAX_VERTICES) continue;
                            if (mm->vert_argb[vi] !=
                                mm->cola_rows[(size_t)row * mm->cola_width + k]) ch++;
                        }
                        for (int q = 0; q < 3; q++)
                            if (ch > bestn[q]) {
                                for (int r = 2; r > q; r--) {
                                    bestn[r] = bestn[r-1]; best[r] = best[r-1];
                                }
                                bestn[q] = ch; best[q] = i;
                                break;
                            }
                    }
                    for (int q = 0; q < 3; q++) {
                        if (best[q] < 0) continue;
                        GameObject *o = objman_get(m2, best[q]);
                        fprintf(stderr, "[cola-test]   staerkste Aenderung #%d: "
                                        "'%s', %d Plaetze, bei %.0f %.0f %.0f\n",
                                q + 1, o->name, bestn[q],
                                o->pos[0], o->pos[1], o->pos[2]);
                    }
                }
                /* Die Namen sind selbst ein Befund -- also zaehlen, nicht
                 * nur drei Beispiele zeigen. */
                {
                    int flash = 0, tot = 0;
                    for (int i = 0; m2 && i < m2->count; i++) {
                        GameObject *o = objman_get(m2, i);
                        if (!o || !o->aob_model || !o->aob_model->cola_rows) continue;
                        tot++;
                        if (!strncasecmp(o->name, "Flash", 5)) flash++;
                    }
                    if (tot)
                        fprintf(stderr, "[cola-test]   Namen: %d von %d beginnen "
                                        "mit \"Flash\"\n", flash, tot);
                    /* Und die uebrigen? Ein Namensverzeichnis, damit "34 von
                     * 101" nicht als "der Rest ist unbekannt" stehenbleibt. */
                    if (getenv("HH_COLA_NAMES"))
                        for (int i = 0; m2 && i < m2->count; i++) {
                            GameObject *o = objman_get(m2, i);
                            if (!o || !o->aob_model || !o->aob_model->cola_rows) continue;
                            fprintf(stderr, "[cola-name] %s\n", o->name);
                        }
                }
                if (n)
                    fprintf(stderr, "[cola-test] %d Objekte mit Bank, Huelle "
                                    "x %.0f..%.0f  y %.0f..%.0f  z %.0f..%.0f, "
                                    "Mitte %.0f %.0f %.0f\n",
                            n, lo[0], hi[0], lo[1], hi[1], lo[2], hi[2],
                            sum[0]/n, sum[1]/n, sum[2]/n);
            }
            if (!pick) {
                fprintf(stderr, "[cola-test] kein Objekt mit Farbbank in '%s'\n", path);
            } else {
                int row = want + 1;
                if (row < 0) row = 0;
                if (row >= pick->cola_states) row = pick->cola_states - 1;
                int slot = pick->argb_slots[0];
                uint32_t vorher = (slot >= 0) ? pick->vert_argb[slot] : 0;
                uint32_t erwartet = pick->cola_rows[(size_t)row * pick->cola_width];
                int n = asw_apply_color_state(-1, want);
                uint32_t nachher = (slot >= 0) ? pick->vert_argb[slot] : 0;
                fprintf(stderr, "[cola-test] Stufe %d -> Zeile %d von %d, %d Objekte; "
                                "Platz %d: vorher %08x, erwartet %08x, nachher %08x -> %s\n",
                        want, row, pick->cola_states, n, slot,
                        vorher, erwartet, nachher,
                        (nachher == erwartet) ? "PASST" : "PASST NICHT");
            }
        }
    }
    /* (399) Selbsttest des Helligkeitsversatzes. Drei Werte je Kanal, und
     * bewusst so gewaehlt, dass zwei davon klemmen muessen: mit +200 muss
     * ein Kanal auf 255 stehenbleiben, mit -200 auf 0. Ein Test, der nur
     * die Mitte trifft, wuerde eine fehlende Klemme nicht sehen. */
    /* (413) Selbsttest des Kontrasts. Vier Werte, und zwei davon muessen
     * klemmen: +100 % treibt den hellsten Kanal auf 255 und den dunkelsten
     * auf 0, -100 % zieht alle drei auf den Grauwert zusammen. */
    {
        const char *e = getenv("HH_SAT_SELFTEST");
        if (e && *e) {
            float pc = (float)atof(e);
            ObjectManager *m3 = objman_get_global();
            /* Ein Modell mit einem BUNTEN Platz suchen, nicht das erste
             * beste: die ersten Objekte dieser Level sind reines Grau
             * (ff929292, ffffffff), und dort ist `x > m` nie wahr -- der
             * Test liefe nur durch einen der beiden Zweige. */
            AOBModel *pick = NULL, *fallback = NULL;
            int pick_slot = -1;
            for (int i = 0; m3 && i < m3->count && !pick; i++) {
                GameObject *o = objman_get(m3, i);
                if (!o || !o->aob_model || !o->aob_model->argb_slots ||
                    o->aob_model->argb_slot_count <= 0) continue;
                if (!fallback) fallback = o->aob_model;
                for (int k = 0; k < o->aob_model->argb_slot_count; k++) {
                    int vi = o->aob_model->argb_slots[k];
                    if (vi < 0 || vi >= AOB_MAX_VERTICES) continue;
                    uint32_t c = o->aob_model->vert_argb[vi];
                    int rr = (c >> 16) & 0xff, gg = (c >> 8) & 0xff, bb = c & 0xff;
                    if (rr != gg || gg != bb) { pick = o->aob_model; pick_slot = vi; break; }
                }
            }
            if (!pick) pick = fallback;
            if (!pick) {
                fprintf(stderr, "[sat-test] kein Objekt mit Farbfeld in '%s'\n", path);
            } else {
                /* Einen BUNTEN Platz suchen. Der erste beste ist in diesen
                 * Leveln oft reines Grau (ff929292), und dort ist `x > m`
                 * nie wahr -- der Test liefe dann nur durch einen der beiden
                 * Zweige und saehe einen Fehler im anderen nicht. */
                int slot = (pick_slot >= 0) ? pick_slot : pick->argb_slots[0];
                uint32_t vor = (slot >= 0) ? pick->vert_argb[slot] : 0;
                float c0[3];
                for (int q = 0; q < 3; q++) c0[q] = (float)((vor >> (16 - 8*q)) & 0xff);
                float mean = (c0[0] + c0[1] + c0[2]) / 3.0f;
                uint32_t erw = vor & 0xff000000u;
                for (int q = 0; q < 3; q++) {
                    float v = asw_contrast_channel(c0[q], mean, pc);
                    if (v < 0.0f) v = 0.0f;
                    if (v > 255.0f) v = 255.0f;
                    erw |= (uint32_t)v << (16 - 8*q);
                }
                int n = asw_saturate_vertex_colors(pc);
                uint32_t nach = (slot >= 0) ? pick->vert_argb[slot] : 0;
                fprintf(stderr, "[sat-test] %+g%%, %d Objekte; Grauwert %.1f; "
                                "vorher %08x, erwartet %08x, nachher %08x -> %s\n",
                        (double)pc, n, (double)mean, vor, erw, nach,
                        (nach == erw) ? "PASST" : "PASST NICHT");
            }
        }
    }
    {
        const char *e = getenv("HH_VCOL_SELFTEST");
        if (e && *e) {
            float d = (float)atof(e);
            ObjectManager *m2 = objman_get_global();
            AOBModel *pick = NULL;
            for (int i = 0; m2 && i < m2->count && !pick; i++) {
                GameObject *o = objman_get(m2, i);
                if (o && o->aob_model && o->aob_model->argb_slots &&
                    o->aob_model->argb_slot_count > 0)
                    pick = o->aob_model;
            }
            if (!pick) {
                fprintf(stderr, "[vcol-test] kein Objekt mit Farbfeld in '%s'\n", path);
            } else {
                int slot = pick->argb_slots[0];
                uint32_t vor = (slot >= 0) ? pick->vert_argb[slot] : 0;
                int er[3];
                for (int q = 0; q < 3; q++) {
                    float v = (float)((vor >> (16 - 8 * q)) & 0xff) + d;
                    if (v < 0.0f) v = 0.0f;
                    if (v > 255.0f) v = 255.0f;
                    er[q] = (int)v;
                }
                uint32_t erw = (vor & 0xff000000u) | ((uint32_t)er[0] << 16)
                             | ((uint32_t)er[1] << 8) | (uint32_t)er[2];
                int n = asw_shift_vertex_colors(d);
                uint32_t nach = (slot >= 0) ? pick->vert_argb[slot] : 0;
                fprintf(stderr, "[vcol-test] delta %+g, %d Objekte; Platz %d: "
                                "vorher %08x, erwartet %08x, nachher %08x -> %s\n",
                        (double)d, n, slot, vor, erw, nach,
                        (nach == erw) ? "PASST" : "PASST NICHT");
            }
        }
    }
    {   /* (1619) INOB = instance: FUN_8c0bade4 case 1 stores its u16, and that
         * u16 is the REGISTER index of the template object of the same tier
         * (LOD1_car_audi03 -> LOD1_car_audi04, LODdummy -> LODdummy; checked
         * in FACTORYAREA with HH_INOB_REF_TRACE).  The template carries the
         * geometry (INMA, model-local); the instance shares it under its own
         * MATR.  Before, the port looked for OBJECT\<name>.AOB (never there),
         * so parked cars were missing while their shadow volume still drew.
         * Chains are followed (a template may itself be an instance).
         * HH_INOB_REF=0 = off. */
        const char *e = getenv("HH_INOB_REF");
        int on = !(e && e[0] == '0'), applied = 0, unresolved = 0;
        for (int i = 0; on && i < g_inob_ref_n; i++) {
            GameObject *o = objman_get(mgr, g_inob_ref_obj[i]);
            if (!o || o->aob_model) continue;
            int v = g_inob_ref_val[i];
            GameObject *t = NULL;
            for (int hop = 0; hop < 8; hop++) {
                if (v < 0 || v >= g_registry_count || g_registry[v].obj_index < 0) { t = NULL; break; }
                t = objman_get(mgr, g_registry[v].obj_index);
                if (!t || t == o) { t = NULL; break; }
                if (t->aob_model) break;
                int nv = -1;   /* the template is itself an instance: follow it */
                for (int j = 0; j < g_inob_ref_n; j++) if (objman_get(mgr, g_inob_ref_obj[j]) == t) { nv = g_inob_ref_val[j]; break; }
                if (nv < 0) { t = NULL; break; }
                v = nv;
            }
            if (t && t->aob_model) {
                o->aob_model = t->aob_model;
                o->model_shared = 1;
                if (o->bounds[3] <= 0.0f) o->bounds[3] = t->bounds[3] > 0.0f ? t->bounds[3] : t->aob_model->radius;
                applied++;
            } else unresolved++;
        }
        if (on && g_inob_ref_n) fprintf(stderr, "[asw] INOB-Instanzen: %d mit Vorlagenmodell, %d ohne (von %d)\n", applied, unresolved, g_inob_ref_n);
    }
    if (getenv("HH_INOB_REF_TRACE")) {   /* (1619) wohin zeigt die u16 hinter INOB? */
        const char *flt = getenv("HH_INOB_REF_TRACE");
        int shown = 0;
        for (int i = 0; i < g_inob_ref_n; i++) {
            GameObject *o = objman_get(mgr, g_inob_ref_obj[i]);
            if (!o || (flt[0] != '1' && !strcasestr(o->name, flt))) continue;
            int v = g_inob_ref_val[i];
            GameObject *t = (v >= 0 && v < g_registry_count && g_registry[v].obj_index >= 0) ? objman_get(mgr, g_registry[v].obj_index) : NULL;
            GameObject *t1 = (v + 1 < g_registry_count && g_registry[v + 1].obj_index >= 0) ? objman_get(mgr, g_registry[v + 1].obj_index) : NULL;
            GameObject *tm = (v - 1 >= 0 && v - 1 < g_registry_count && g_registry[v - 1].obj_index >= 0) ? objman_get(mgr, g_registry[v - 1].obj_index) : NULL;
            if (shown++ < 40)
                fprintf(stderr, "[inob] '%s' u16 %d -> reg[v-1] '%s' | reg[v] '%s' (%s) | reg[v+1] '%s'  (Register %d)\n", o->name, v,
                        tm ? tm->name : "-", t ? t->name : "-", t && t->aob_model ? "Modell" : "leer", t1 ? t1->name : "-", g_registry_count);
        }
    }
    /* (408) LODO aufloesen: Registerindex -> GameObject. Erst hier, denn ein
     * Verweis darf auf ein Objekt zeigen, das spaeter in der Datei steht. */
    {
        int resolved = 0, no_owner = 0, bad_idx = 0, ref_no_obj = 0, ref_no_model = 0;
        int applied = 0;
        for (int i = 0; i < g_lodo_count; i++) {
            AswLodoRef *r = &g_lodo[i];
            if (r->owner_reg >= 0 && r->owner_reg < g_registry_count)
                r->owner_obj = g_registry[r->owner_reg].obj_index;
            if (r->ref_reg >= 0 && r->ref_reg < g_registry_count)
                r->ref_obj = g_registry[r->ref_reg].obj_index;
            else
                bad_idx++;
            if (r->owner_obj < 0) no_owner++;
            if (r->ref_obj < 0)   ref_no_obj++;
            else {
                GameObject *t = objman_get(mgr, r->ref_obj);
                if (!t || !t->aob_model) ref_no_model++;
                else if (r->owner_obj >= 0) {
                    resolved++;
                    /* RETRAKTIERT (417): Diese Anwendung stand auf einem um
                     * eins verschobenen Index. Mit dem korrigierten Index
                     * zeigt ein `LODO` auf den `LODdummy_*`-Traeger der
                     * Gruppe -- dessen Modell zu teilen gaebe jeder Stufe die
                     * Stellvertreterkiste, nicht das Fahrzeug. Der Schalter
                     * `HH_ASW_LODO=1` bleibt nur als Messwerkzeug stehen;
                     * Vorgabe ist und bleibt AUS. Siehe todo (417).
                     *
                     * (409) Den Verweis anwenden: das Modell des Ziels
                     * TEILEN, nicht kopieren. `sizeof(AOBModel)` ist
                     * 736 816 Byte -- ein memcpy je Verweis waere allein
                     * fuer FACTORYAREA 770 MB. `model_shared` sorgt dafuer,
                     * dass `objman_clear()` es nur einmal freigibt.
                     *
                     * Nur setzen, wenn der Verweiser noch keins hat: ein
                     * Objekt mit eigener Geometrie darf nicht ueberschrieben
                     * werden, und sein eigenes Modell wuerde dabei lecken. */
                    /* (409) Anwenden ist **standardmaessig aus**, und das ist
                     * kein Zoegern, sondern eine Notwendigkeit: das Teilen
                     * setzt voraus, dass `objman_clear()`/`objman_remove()`
                     * das `model_shared`-Bit pruefen, und diese beiden
                     * Stellen liegen in `src/object.c` -- Arbeitsstand des
                     * Nutzers, also nicht mitcommittiert. Ein Baum, in dem
                     * das Teilen liefe, die Pruefung aber fehlte, wuerde beim
                     * Levelwechsel doppelt freigeben. `HH_ASW_LODO=1`
                     * schaltet es ein, sobald die Pruefung da ist. */
                    static int use_lodo = -1;
                    if (use_lodo < 0) {
                        const char *e = getenv("HH_ASW_LODO");
                        use_lodo = (e && e[0] == '1') ? 1 : 0;
                    }
                    GameObject *o = use_lodo ? objman_get(mgr, r->owner_obj) : NULL;
                    if (o && !o->aob_model) {
                        o->aob_model    = t->aob_model;
                        o->model_shared = 1;
                        if (o->bounds[3] <= 0.0f) o->bounds[3] = t->bounds[3];
                        applied++;
                        if (getenv("HH_ASW_LODO_NAMES") && applied <= 6) {
                            /* Wo liegen die Vertices des geteilten Modells --
                             * modell-lokal (nahe 0) oder schon in Weltkoordinaten
                             * (nahe der Position des ZIELS)? Davon haengt ab, ob
                             * die geteilte Geometrie beim Verweiser landet oder
                             * exakt auf dem Ziel. */
                            double c[3] = {0,0,0};
                            int nv = t->aob_model->vertex_count;
                            for (int q = 0; q < nv; q++) {
                                c[0] += t->aob_model->vertices[q].x;
                                c[1] += t->aob_model->vertices[q].y;
                                c[2] += t->aob_model->vertices[q].z;
                            }
                            if (nv) { c[0]/=nv; c[1]/=nv; c[2]/=nv; }
                            fprintf(stderr, "[lodo] '%s' @%.0f %.0f %.0f <- '%s' "
                                            "@%.0f %.0f %.0f, Modellschwerpunkt "
                                            "%.0f %.0f %.0f (%d Vertices)\n",
                                    o->name, o->pos[0], o->pos[1], o->pos[2],
                                    t->name, t->pos[0], t->pos[1], t->pos[2],
                                    c[0], c[1], c[2], nv);
                        }
                    }
                }
            }
        }
        /* (416) Passt `LODM`s Stufenzahl zu den `LODO`-Verweisen?
         * Der ROM legt neben die Entfernungstabelle ein `count`-Zeigerfeld,
         * dessen Platz 0 das Objekt selbst ist -- es muesste also
         * `count == 1 + Zahl der LODO-Verweise auf dieses Objekt` gelten.
         * Das ist die Probe, die sagt, ob beide Tags dieselbe Struktur
         * meinen; sie kostet nichts und traegt die ganze Deutung. */
        {
            int scan_lodm = 0;
            for (int k = 0; k + 4 <= file_size; k++)
                if (!memcmp(data + k, "LODM", 4)) scan_lodm++;
            int fit = 0, off_by = 0, no_obj = 0, g_lodm_shown = 0;
            int cmin = 99, cmax = -1;
            for (int i = 0; i < g_lodm_count; i++) {
                AswLodmEntry *e = &g_lodm[i];
                if (e->owner_reg >= 0 && e->owner_reg < g_registry_count)
                    e->owner_obj = g_registry[e->owner_reg].obj_index;
                if (e->owner_obj < 0) no_obj++;
                if (e->count < cmin) cmin = e->count;
                if (e->count > cmax) cmax = e->count;
                /* Beide Richtungen pruefen, statt eine zu unterstellen:
                 * zeigen LODO-Verweise AUF dieses Objekt, oder traegt es
                 * selbst welche? Die erste Fassung hat nur die eine Richtung
                 * gefragt und 0 von 22 Treffern gemeldet -- eine Zahl, die
                 * ohne die Gegenrichtung wie eine Widerlegung aussieht. */
                int refs_to = 0, refs_by = 0;
                for (int j = 0; j < g_lodo_count; j++) {
                    if (g_lodo[j].ref_reg   == e->owner_reg) refs_to++;
                    if (g_lodo[j].owner_reg == e->owner_reg) refs_by++;
                }
                if (e->count == refs_by || e->count == refs_by + 1 ||
                    e->count == refs_to || e->count == refs_to + 1) fit++;
                else off_by++;
                if (g_lodm_shown < 6) {
                    g_lodm_shown++;
                    fprintf(stderr, "[lodm] count=%d, Verweise auf mich %d, "
                                    "von mir %d, Entfernungen", e->count, refs_to, refs_by);
                    for (int k = 0; k < e->stored; k++)
                        fprintf(stderr, " %g", (double)e->dist[k]);
                    fprintf(stderr, "\n");
                }
            }
            if (g_lodm_count || scan_lodm)
                fprintf(stderr, "[asw] LODM: %d von %d Marken gelesen, Stufenzahl "
                                "%d..%d; passt zu einer der vier LODO-Beziehungen: "
                                "%d ja, %d nein; %d ohne Objekt\n",
                        g_lodm_count, scan_lodm, (cmax < 0 ? 0 : cmin), (cmax < 0 ? 0 : cmax),
                        fit, off_by, no_obj);
        }
        /* (417) Woher kommt die Verschiebung um eins? Die ersten
         * Registereintraege ausdrucken -- steht ganz vorn einer, den der DC
         * nicht anlegt? */
        if (getenv("HH_ASW_LODGRP"))
            for (int r = 0; r < 4 && r < g_registry_count; r++) {
                GameObject *o = (g_registry[r].obj_index >= 0)
                              ? objman_get(mgr, g_registry[r].obj_index) : NULL;
                fprintf(stderr, "[lodgrp] Register[%d] %s Ordnungszahl %d "
                                "Dateioffset 0x%x obj='%s'\n",
                        r, g_registry[r].kind == ASW_REG_LGTS ? "LGTS" : "OBJS",
                        g_registry[r].ordinal, g_registry[r].file_off,
                        o ? o->name : "(keins)");
            }
        /* (417) Der Verdacht aus der Gruppenansicht: alle Stufen einer Gruppe
         * verweisen auf `LODM-Traeger - 1`. Wenn das systematisch ist, ist
         * der Index um eins verschoben und das eigentliche Ziel ist der
         * `LODM`-Traeger selbst. Beide Lesarten gegeneinander zaehlen. */
        {
            int at = 0, at_plus1 = 0, neither = 0;
            for (int j = 0; j < g_lodo_count; j++) {
                int r = g_lodo[j].ref_reg;
                int has_lodm_at = 0, has_lodm_next = 0;
                for (int i = 0; i < g_lodm_count; i++) {
                    if (g_lodm[i].owner_reg == r)     has_lodm_at = 1;
                    if (g_lodm[i].owner_reg == r + 1) has_lodm_next = 1;
                }
                if (has_lodm_at)        at++;
                else if (has_lodm_next) at_plus1++;
                else                    neither++;
            }
            if (g_lodo_count)
                fprintf(stderr, "[asw] LODO-Ziel traegt LODM: bei ref %d, bei ref+1 %d, "
                                "keins von beiden %d\n", at, at_plus1, neither);
        }
        /* (417) Wie findet eine LOD-Gruppe zusammen? Fuer die ersten
         * LODM-Traeger die Nachbarschaft im Register ausdrucken -- Index,
         * Art, Objektname -- und die LODO-Verweise, die dort liegen.
         * `HH_ASW_LODGRP=1`. */
        if (getenv("HH_ASW_LODGRP")) {
            int shown = 0;
            for (int i = 0; i < g_lodm_count && shown < 3; i++) {
                AswLodmEntry *e = &g_lodm[i];
                if (e->owner_reg < 0 || e->owner_reg >= g_registry_count) continue;
                shown++;
                GameObject *ow = (e->owner_obj >= 0) ? objman_get(mgr, e->owner_obj) : NULL;
                fprintf(stderr, "[lodgrp] LODM bei Register[%d] count=%d obj='%s'\n",
                        e->owner_reg, e->count, ow ? ow->name : "(keins)");
                for (int r = e->owner_reg - 2; r <= e->owner_reg + 6; r++) {
                    if (r < 0 || r >= g_registry_count) continue;
                    GameObject *o = (g_registry[r].obj_index >= 0)
                                  ? objman_get(mgr, g_registry[r].obj_index) : NULL;
                    /* traegt dieser Registereintrag einen LODO-Verweis? */
                    int lo = -1, lv = -1;
                    for (int j = 0; j < g_lodo_count; j++)
                        if (g_lodo[j].owner_reg == r) { lo = g_lodo[j].ref_reg;
                                                        lv = g_lodo[j].level; break; }
                    fprintf(stderr, "[lodgrp]   Register[%3d] %s obj='%s'%s",
                            r, g_registry[r].kind == ASW_REG_LGTS ? "LGTS" : "OBJS",
                            o ? o->name : "(keins)",
                            (r == e->owner_reg) ? "  <- LODM" : "");
                    if (lo >= 0) {
                        GameObject *t = (lo < g_registry_count &&
                                         g_registry[lo].obj_index >= 0)
                                      ? objman_get(mgr, g_registry[lo].obj_index) : NULL;
                        fprintf(stderr, "  LODO -> Register[%d] '%s' Stufe %d",
                                lo, t ? t->name : "(keins)", lv);
                    }
                    fprintf(stderr, "\n");
                }
            }
        }
        /* (415) Was steht in der Stufe, und passt sie zum Namen?
         * `lod_cull_pass()` leitet die Stufe aus dem NAMEN ab
         * (`LOD<n>_`, `LODdummy_`) und behaelt je Grundnamen die HOECHSTE.
         * Die Datei traegt eine eigene Stufe im `LODO`-Satz -- wenn beide
         * auseinandergehen, raet die Namensheuristik. */
        {
            int lv[8] = {0}, lv_other = 0, name_lv_match = 0, name_lv_diff = 0, no_name_lv = 0;
            for (int i = 0; i < g_lodo_count; i++) {
                int L = g_lodo[i].level;
                if (L >= 0 && L < 8) lv[L]++; else lv_other++;
                if (g_lodo[i].owner_obj < 0) continue;
                GameObject *o = objman_get(mgr, g_lodo[i].owner_obj);
                if (!o) continue;
                int nl = -1, n = 0; char sfx[64];
                if (!strncasecmp(o->name, "LODdummy_", 9)) nl = 0;
                else if (sscanf(o->name, "LOD%d_%63s", &n, sfx) == 2 && n > 0) nl = n;
                else {
                    const char *u = strstr(o->name, "_LOD");
                    if (u && sscanf(u, "_LOD%d", &n) == 1) nl = n;
                }
                if (nl < 0) no_name_lv++;
                else if (nl == L) name_lv_match++;
                else name_lv_diff++;
            }
            fprintf(stderr, "[asw] LODO-Stufen:");
            for (int k = 0; k < 8; k++) if (lv[k]) fprintf(stderr, " %d=%d", k, lv[k]);
            if (lv_other) fprintf(stderr, " sonstige=%d", lv_other);
            fprintf(stderr, "; Name gegen Datei: %d gleich, %d verschieden, "
                            "%d ohne Stufe im Namen\n",
                    name_lv_match, name_lv_diff, no_name_lv);
        }
        /* Gegenzahl aus dem Bytestrom -- sonst sieht "454 Verweise" aus wie
         * "alle", und die nicht gesehenen erschienen als Null statt als
         * Luecke. Dieselbe Lehre wie (403). */
        int scan_lodo = 0;
        for (int k = 0; k + 4 <= file_size; k++)
            if (!memcmp(data + k, "LODO", 4)) scan_lodo++;
        if (g_lodo_count || scan_lodo)
            fprintf(stderr, "[asw] LODO: %d von %d Marken gelesen, %d aufloesbar, "
                            "%d Modelle geteilt (Index ausserhalb %d, Verweiser ohne "
                            "Objekt %d, Ziel ohne Objekt %d, Ziel ohne Modell %d)\n",
                    g_lodo_count, scan_lodo, resolved, applied, bad_idx, no_owner,
                    ref_no_obj, ref_no_model);
    }
    asw_report_walk(data, file_size);
    if (g_inma_seen || g_inma_inline) {
        int scan = 0;
        for (int k = 0; k + 4 <= file_size; k++)
            if (!memcmp(data + k, "INMA", 4)) scan++;
        fprintf(stderr, "[asw] INMA: %d von %d Marken gesehen, %d mit eigener "
                        "Geometrie, %d ohne, %d ohne Name/MATR (davon %d ohne Name, "
                        "%d ohne MATR)\n",
                g_inma_seen, scan, g_inma_inline, g_inma_empty, g_inma_nogate,
                g_inma_noname, g_inma_nomatr);
    }
    g_inma_inline = g_inma_empty = g_inma_seen = g_inma_nogate = 0;
    g_inma_noname = g_inma_nomatr = 0;
    if (g_inob_seen) {
        int scan = 0;
        for (int k = 0; k + 4 <= file_size; k++)
            if (!memcmp(data + k, "INOB", 4)) scan++;
        fprintf(stderr, "[asw] INOB: %d von %d Marken bearbeitet, %d ohne NAME\n",
                g_inob_seen, scan, g_inob_nogate);
    }
    g_inob_seen = g_inob_nogate = 0;
    if (g_no_uv_objs)
        fprintf(stderr, "[asw] Objekte mit SIND aber ohne UVVE: %d "
                        "(der DC nullt dort die UV-Indizes, siehe (423))\n",
                g_no_uv_objs);
    g_no_uv_objs = 0;
    if (g_prop_tries) {
        int parsed = 0, e = 0, el = 0, es = 0;
        aob_load_stats(&parsed, &e, &el, &es);
        fprintf(stderr, "[asw] externe Props: %d gesucht, %d ohne brauchbares "
                        "Modell; davon %d ueberhaupt geparst. Seit (425) ist "
                        "das fast nur noch INOB, und INOB hat per Format keine "
                        "Geometrie -- die Suche ist dort erwartungsgemaess "
                        "vergeblich\n",
                g_prop_tries, g_prop_missing, parsed);
    }
    g_prop_tries = g_prop_missing = 0;
    if (g_cola_objs || g_lmap_objs)
        fprintf(stderr, "[asw] COLA: %d Objekte, davon %d mit A == ARGB-Gesamtzahl, "
                        "%d zugleich mit LMAP; Farbbank behalten %d, verworfen %d; "
                        "LMAP-Objekte insgesamt %d\n",
                g_cola_objs, g_cola_match, g_cola_with_lmap,
                g_cola_kept, g_cola_mismatch, g_lmap_objs);
    fprintf(stderr, "[asw] Eckfarben nach ARGB-Index (1169): %d Objekte, %d verworfen (Index ausserhalb)\n",
            g_corner_argb_objs, g_corner_argb_rejected);
    g_corner_argb_objs = g_corner_argb_rejected = 0;
    g_cola_objs = g_cola_match = g_cola_with_lmap = g_lmap_objs = 0;
    g_cola_kept = g_cola_mismatch = 0;
    fprintf(stderr, "[asw] loaded %d objects from '%s'\n", objects_created, path);
    if (g_asw_sum_on) {
        const char *b = strrchr(path, '\\'); b = b ? b + 1 : path;
        char up[128]; int k = 0; for (; b[k] && k < 127; k++) up[k] = (char)toupper((unsigned char)b[k]); up[k] = 0;
        aob_sum_print(&g_asw_sum, up);
    }
    return objects_created;
}

/* Archive entry path of the .ASW most recently loaded, for callers that
 * need to know which scene is actually up -- see asb_api.c's API[56],
 * where a script names the .ASW it expects and that has to be compared
 * against the one the level scene auto-loaded. */
static char g_asw_current_path[512];

/* (1920) The world ends with its level.  A remembered name made API[56] say
 * "already loaded" when the next level with a scripted world wanted the same
 * file -- also with a menu in between -- and it started without any world. */
void asw_forget_current(void) { g_asw_current_path[0] = 0; }

const char *asw_current_path(void)
{
    return g_asw_current_path[0] ? g_asw_current_path : NULL;
}

int asw_load_to_global(const char *path)
{
    ObjectManager *mgr = objman_get_global();
    if (!mgr) return -1;
    int n = asw_load(path, mgr);
    if (n > 0 && path)
        snprintf(g_asw_current_path, sizeof(g_asw_current_path), "%s", path);
    {   /* (1618) HH_OBJ_FIND=<name part>: list matching objects (pos, flags,
         * vertex bounds in model space) without hiding them */
        const char *h = getenv("HH_OBJ_FIND");
        for (int i = 0; h && h[0] && i < mgr->count; i++) {
            GameObject *o = mgr->slots[i];
            if (!o || !o->name[0] || !strcasestr(o->name, h)) continue;
            const AOBModel *m = o->aob_model;
            float lo[3] = { 1e9f, 1e9f, 1e9f }, hi[3] = { -1e9f, -1e9f, -1e9f };
            for (int v = 0; m && v < m->vertex_count; v++) {
                float q[3] = { m->vertices[v].x, m->vertices[v].y, m->vertices[v].z };
                for (int k = 0; k < 3; k++) { if (q[k] < lo[k]) lo[k] = q[k]; if (q[k] > hi[k]) hi[k] = q[k]; }
            }
            fprintf(stderr, "[objfind] %d '%s' pos (%.0f %.0f %.0f) Flaggen %#x mode %d Ecken %d Flaechen %d  x %.0f..%.0f y %.0f..%.0f z %.0f..%.0f  Kugel (%.0f %.0f %.0f) r %.0f\n",
                    i, o->name, o->pos[0], o->pos[1], o->pos[2], (unsigned)o->flags, (int)o->render_mode,
                    m ? m->vertex_count : -1, m ? m->surface_count : -1, lo[0], hi[0], lo[1], hi[1], lo[2], hi[2], o->bounds[0], o->bounds[1], o->bounds[2], o->bounds[3]);
            if (m && getenv("HH_OBJ_FIND_SURF"))
                for (int si = 0; si < m->surface_count && si < AOB_MAX_SURFACES; si++)
                    fprintf(stderr, "[objfind]     Flaeche %d '%s' vram %08x hat_alpha %d alpha_cut %d\n", si, m->surf_texture[si],
                            (unsigned)m->surf_vram[si], (int)m->surf_has_alpha[si], (int)m->surf_alpha_cut[si]);
            if (m && getenv("HH_OBJ_FIND_SURF"))
                fprintf(stderr, "[objfind]     draw_type %d render_mode %d asw_alpha %d alpa0_set %d\n", (int)o->draw_type, (int)o->render_mode, (int)o->asw_alpha, (int)o->alpa0_set);
            if (o->flags & OBJ_FLAG_USE_WORLD_MATRIX)
                fprintf(stderr, "[objfind]     MATR %.2f %.2f %.2f | %.2f %.2f %.2f | %.2f %.2f %.2f  tag %.4s\n",
                        o->world_matrix[0], o->world_matrix[1], o->world_matrix[2], o->world_matrix[4], o->world_matrix[5], o->world_matrix[6],
                        o->world_matrix[8], o->world_matrix[9], o->world_matrix[10], (const char *)&o->data_tag);
        }
    }
    {   /* (1169) HH_HIDE_OBJ=<name part>: hide matching objects -- a probe to
         * find which object draws something on screen */
        const char *h = getenv("HH_HIDE_OBJ");
        for (int i = 0; h && h[0] && i < mgr->count; i++) {
            GameObject *o = mgr->slots[i];
            if (o && o->name[0] && strcasestr(o->name, h)) {
                if (getenv("HH_HIDE_OBJ_DUMP") && o->aob_model) {
                    const AOBModel *m = o->aob_model;
                    fprintf(stderr, "[asw]   Flags 0x%x render_mode %d asw_alpha %d tag %.4s pos (%.1f %.1f %.1f) scale %.2f\n",
                            (unsigned)o->flags, (int)o->render_mode, (int)o->asw_alpha, (const char *)&o->data_tag,
                            o->pos[0], o->pos[1], o->pos[2], o->scale);
                    fprintf(stderr, "[asw]   expl_argb %d argb_count %d Indizes %d: argb_idx %u %u %u %u  vert %u %u %u %u\n",
                            m->has_explicit_argb, m->argb_count, m->index_count,
                            m->argb_indices[0], m->argb_indices[1], m->argb_indices[2], m->argb_indices[3],
                            (unsigned)m->indices[0], (unsigned)m->indices[1], (unsigned)m->indices[2], (unsigned)m->indices[3]);
                    for (int v = 0; v < m->vertex_count && v < 4; v++)
                        fprintf(stderr, "[asw]   Ecke %d (%.1f %.1f %.1f)\n", v, m->vertices[v].x, m->vertices[v].y, m->vertices[v].z);
                    fprintf(stderr, "[asw]   COLA Zustaende %d Breite %d Gruppe %d Stufe %d, Ecken %d, vert_argb[0..3] %08x %08x %08x %08x\n",
                            m->cola_states, m->cola_width, m->cola_group, m->cola_level, m->vertex_count,
                            m->vert_argb[0], m->vert_argb[1], m->vert_argb[2], m->vert_argb[3]);
                    for (int si = 0; si < m->surface_count; si++) {   /* (1449) Streifen je Flaeche */
                        int sum = 0;
                        for (int k = 0; k < m->surf_strip_count[si]; k++) sum += m->surf_strip_lens[si][k];
                        fprintf(stderr, "[asw]   Flaeche %d: %d Streifen, Summe %d, Indizes %d (Start %d)\n", si,
                                m->surf_strip_count[si], sum, m->surf_idx_count[si], m->surf_idx_start[si]);
                    }
                    {   int bad = 0, mx = -1;   /* (1449) Indizes ausserhalb der Ecken */
                        for (int q = 0; q < m->index_count; q++) { int v = (int)m->indices[q]; if (v > mx) mx = v; if (v < 0 || v >= m->vertex_count) bad++; }
                        fprintf(stderr, "[asw]   Indizes %d, groesster %d, ausserhalb %d (Ecken %d)\n", m->index_count, mx, bad, m->vertex_count); }
                    {   const char *gd = getenv("HH_OBJ_GEOM_DUMP");   /* (1449) Ecken + Streifen in eine Datei */
                        FILE *gf = gd ? fopen(gd, "w") : NULL;
                        if (gf) {
                            for (int q = 0; q < m->vertex_count; q++) fprintf(gf, "v %f %f %f\n", m->vertices[q].x, m->vertices[q].y, m->vertices[q].z);
                            for (int si = 0; si < m->surface_count; si++) {
                                int c = m->surf_idx_start[si];
                                for (int k = 0; k < m->surf_strip_count[si]; k++) {
                                    fprintf(gf, "s %d", si);
                                    for (int q = 0; q < m->surf_strip_lens[si][k]; q++, c++) fprintf(gf, " %d", (int)m->indices[c]);
                                    fprintf(gf, "\n");
                                }
                            }
                            fclose(gf);
                        }
                    }
                    fprintf(stderr, "[asw]   ARGB-Tabelle:");   /* (1449) */
                    for (int q = 0; q < m->argb_count && q < 64; q++) fprintf(stderr, " %08x", m->argb_table[q]);
                    fprintf(stderr, "\n");
                    for (int si = 0; si < m->surface_count; si++)
                        fprintf(stderr, "[asw]   Flaeche %d Tex '%s' Env '%s' argb %08x add %d alpha %d Idx %d\n", si,
                                m->surf_texture[si], m->surf_env_texture[si], m->surf_argb[si],
                                m->surf_additive[si], m->surf_has_alpha[si], m->surf_idx_count[si]);
                    continue;
                }
                o->flags &= ~OBJ_FLAG_VISIBLE;
                fprintf(stderr, "[asw] HH_HIDE_OBJ: '%s' ausgeblendet\n", o->name);
            }
        }
    }
    {   /* (1449) HH_OBJ_NEAR="<x>:<z>:<r>": every object whose position lies within
         * r (XZ) -- name, flags, alpha, surfaces with texture/additive/alpha */
        const char *nr = getenv("HH_OBJ_NEAR"); float nx, nz, rr;
        if (nr && sscanf(nr, "%f:%f:%f", &nx, &nz, &rr) == 3)
            for (int i = 0; i < mgr->count; i++) {
                GameObject *o = mgr->slots[i];
                if (!o || !o->aob_model) continue;
                float dx = o->pos[0] - nx, dz = o->pos[2] - nz;
                if (dx * dx + dz * dz > rr * rr) continue;
                const AOBModel *m = o->aob_model;
                fprintf(stderr, "[near] %d '%s' pos (%.0f %.0f %.0f) Flags 0x%x alpha %d Flaechen %d Ecken %d:", i, o->name,
                        o->pos[0], o->pos[1], o->pos[2], (unsigned)o->flags, (int)o->asw_alpha, m->surface_count, m->vertex_count);
                for (int si = 0; si < m->surface_count; si++)
                    fprintf(stderr, " [%s a%d t%d alp%d c%08x e%d n%d]", m->surf_texture[si], m->surf_additive[si], m->surf_has_alpha[si], (int)AOB_SURF_ALPHA(m, si), (unsigned)m->surf_argb[si], (int)m->surf_env_mode[si], (int)m->surf_nofog[si]);
                fprintf(stderr, "\n");
            }
    }
    if (getenv("HH_WORLD_NORMALS_DUMP")) {   /* (1169) which world objects carry normals (= get lit) */
        for (int i = 0; i < mgr->count; i++) {
            GameObject *o = mgr->slots[i];
            if (!o || !o->aob_model) continue;
            const AOBModel *m = o->aob_model;
            int nn = 0;
            for (int v = 0; v < m->vertex_count && v < AOB_MAX_VERTICES; v++)
                if (m->vert_normals[v][0] != 0 || m->vert_normals[v][1] != 0 || m->vert_normals[v][2] != 0) nn++;
            fprintf(stderr, "[asw] OBJ %4.4s %3d '%s' Ecken %d mit Normalen %d ARGB %d expl %d Mitte (%.0f %.0f %.0f) r %.0f\n",
                    (const char *)&o->data_tag, i, o->name, m->vertex_count, nn, m->argb_count, m->has_explicit_argb,
                    o->bounds[0], o->bounds[1], o->bounds[2], o->bounds[3]);
        }
    }
    {
        static int slo = -1;
        if (slo < 0) { const char *e = getenv("HH_SUN_LEFTOVER_OLD"); slo = (e && e[0] == '1'); }
        if (!slo && g_sun_left_on && g_asw_lights.count > 0 && asw_first_named_sun() < 0) {   /* (2036) */
            asw_add_light(&g_sun_left);
            fprintf(stderr, "[asw] kein SUNL: Satz 0 bleibt die Sonne des vorigen Levels, Richtung (%.3f %.3f %.3f) Farbe (%.2f %.2f %.2f)\n",
                    g_sun_left.dir[0], g_sun_left.dir[1], g_sun_left.dir[2],
                    g_sun_left.colour[0], g_sun_left.colour[1], g_sun_left.colour[2]);
        }
    }
    if (g_asw_lights.count > 0) {
        int by_type[4] = {0,0,0,0};
        for (int i = 0; i < g_asw_lights.count; i++) {
            int t = g_asw_lights.lights[i].type;
            if (t >= 0 && t < 4) by_type[t]++;
        }
        fprintf(stderr, "[asw] LGTS lights: %d (omni %d, spot %d, direct %d, sun %d)\n",
                g_asw_lights.count, by_type[0], by_type[1], by_type[2], by_type[3]);
        if (getenv("HH_LIGHT_DUMP"))   /* (1155) both colours of every light */
            for (int i = 0; i < g_asw_lights.count; i++) {
                const AswLight *l = &g_asw_lights.lights[i];
                fprintf(stderr, "[asw] Licht %2d Typ %d I %.2f A (%.2f %.2f %.2f) B (%.2f %.2f %.2f)\n", i, l->type,
                        l->intensity, l->colour[0], l->colour[1], l->colour[2], l->colour_b[0], l->colour_b[1], l->colour_b[2]);
                fprintf(stderr, "[asw]          HOTS %.3f FALL %.3f FASR %.1f FAER %.1f NAER %.1f Lage (%.1f %.1f %.1f) Richtung (%.3f %.3f %.3f) '%s'\n",
                        l->hotspot, l->falloff, l->far_start, l->far_end, l->near_end, l->pos[0], l->pos[1], l->pos[2],
                        l->dir[0], l->dir[1], l->dir[2], l->name);   /* (1168) */
            }
    }
    if (n > 0) asw_load_backdrop_fallback();
    return n;
}

/* Load the archive's own Backdrop when no script has.
 *
 * On hardware the backdrop is a scripted asset: the level's ASB calls API[57],
 * which is the port's api_057 -> abd_parse() path. The port's level scene is a
 * harness -- it loads the first `.ASW` in the archive directly and runs no
 * level script -- so that call never happens and the sky stays empty. Every
 * level archive on CD1 that has a backdrop at all has exactly **one** `.ABD`
 * in it, so "the archive's only backdrop" is unambiguous.
 *
 * This never overrides the script: it only fires when nothing is loaded. */
void asw_load_backdrop_fallback(void)
{
    if (g_backdrop.subobj_count > 0 || g_backdrop.bcol_count > 0) return;

    int ec = game_ahf_entry_count();
    for (int i = 0; i < ec; i++) {
        const char *p = game_ahf_entry_path(i);
        if (!p) continue;
        int len = (int)strlen(p);
        if (len < 5 || strcasecmp(p + len - 4, ".ABD") != 0) continue;
        if (!game_ahf_find_entry(p)) continue;
        int size = game_ahf_entry_size();
        const uint8_t *data = (const uint8_t *)game_ahf_entry_data();
        if (!data || size <= 0) continue;
        /* abd_parse() returns the byte offset it consumed, negative on a
         * header mismatch -- not 0 for success. */
        if (abd_parse(data, size, &g_backdrop) > 0) {
            fprintf(stderr, "[backdrop] %s -> '%s' (%d BCOL, %d sub-object(s))\n",
                    p, g_backdrop.name, g_backdrop.bcol_count,
                    g_backdrop.subobj_count);
            return;
        }
        asw_clear_backdrop();
    }
}

static int g_show_collision = 0;

void asw_toggle_collision_render(void) { g_show_collision ^= 1; }

/* Draw the level's sky gradient from the loaded Backdrop's BCOL colours.
 *
 * `.abd` files carry a `BCOL` block of plain RGB float triples described as
 * sky-gradient colours (format closed and verified 41/41 byte-exact, see
 * AGENTS.md). Real data backs the reading: BACKDROP_BEACHAREA has exactly two,
 * BCOL[0] = (0.365, 0.663, 0.929) -- sky blue -- and BCOL[1] =
 * (0.620, 0.671, 0.647), a hazy grey-green horizon.
 *
 * This is only the gradient. The panorama mesh the same file carries is drawn
 * on top of it by render_backdrop_geometry() below, which needs the gradient
 * underneath: the strip is 256 reference pixels tall and never covers the
 * whole screen.
 *
 * Drawn first, with depth test and depth write off, so everything else covers
 * it -- this is the background, not geometry at a distance. */
static int backdrop_stretch(void)      /* (2019) HH_BACKDROP_STRETCH=1 = panorama by width and height apart (old) */
{
    static int v = -1;
    if (v < 0) { const char *e = getenv("HH_BACKDROP_STRETCH"); v = e && e[0] == '1'; }
    return v;
}

/* (2068) The sky is not at infinity: every panorama vertex gets W = G_8c23fcc0
 * (0x8c02ec62) and 1/W (0x8c02eca0), 20000 or 8000 in S69_DN.  On the PVR it
 * therefore hides whatever lies further away -- the night sea off the ship's
 * deck ends there, below the foot of the hills.  Depth of that W under the
 * camera's projection; HH_BACKDROP_FAR_OLD=1 = at the far plane, as before. */
static int backdrop_far_old(void)
{
    static int v = -1;
    if (v < 0) { const char *e = getenv("HH_BACKDROP_FAR_OLD"); v = e && e[0] == '1'; }
    return v;
}
static float backdrop_ndc_z(void)
{
    float zf = kmyReversedZ() ? 0.0f : 1.0f;               /* (1632) far plane */
    const Camera *cam = camera_get_active();
    if (backdrop_far_old() || !cam || cam->proj[11] != -1.0f) return zf;
    float z = -cam->proj[10] + cam->proj[14] / asw_draw_distance();
    if (kmyReversedZ()) return z > 0.0f ? z : 0.0f;
    return z < 1.0f ? z : 1.0f;
}

static void render_backdrop_gradient(void)
{
    if (g_backdrop.bcol_count < 1) return;

    const float *top = g_backdrop.bcol_colors[0];
    const float *bot = g_backdrop.bcol_colors[g_backdrop.bcol_count > 1 ? 1 : 0];

    /* Save and restore the whole enable/colour/depth state rather than
     * undoing changes by hand. Doing it by hand is what broke the first
     * version of this: GL_LIGHTING and GL_BLEND were disabled and never
     * re-enabled, and the last glColor leaked, which tinted Jack sky-blue. */
    glPushAttrib(GL_ENABLE_BIT | GL_CURRENT_BIT | GL_DEPTH_BUFFER_BIT);

    glDisable(GL_TEXTURE_2D);
    glDisable(GL_LIGHTING);
    glDisable(GL_BLEND);

    /* Drawn at the far plane (z = 1.0 in NDC) with the depth test ON and depth
     * writes OFF, so it fills only pixels nothing has claimed yet.
     *
     * This is what makes it safe to run from level_post_render_hook(), which --
     * as the name says -- fires AFTER the objects are drawn. The first version
     * disabled the depth test and painted a full-screen quad, which overwrote
     * Jack: his silhouette then showed as a hole in the floor, because he had
     * already written depth so the floor was not drawn over him, and the
     * gradient was what remained. Sky-blue Jack, from a background. */
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(kmyDepthFn(GL_LEQUAL));
    glDepthMask(backdrop_far_old() ? GL_FALSE : GL_TRUE);

    glMatrixMode(GL_PROJECTION); glPushMatrix(); glLoadIdentity();
    glMatrixMode(GL_MODELVIEW);  glPushMatrix(); glLoadIdentity();

    glBegin(GL_QUADS);
        glColor4f(bot[0], bot[1], bot[2], 1.0f);
        const float zf = backdrop_ndc_z();
        /* (2019) in a window taller than 4:3 the gradient spans the 4:3 area in
         * the middle, plain colour beyond it, so it meets the panorama's edge. */
        float gy = 1.0f;
        int gw = 0, gh = 0;
        kmyGetDisplayRegionSize(&gw, &gh);
        if (gw > 0 && gh > 0 && gw * 3 < gh * 4 && !backdrop_stretch()) gy = (float)gw * 0.75f / (float)gh;
        if (gy < 1.0f) {
            glVertex3f(-1.0f, -1.0f, zf); glVertex3f(1.0f, -1.0f, zf);
            glVertex3f( 1.0f, -gy, zf);   glVertex3f(-1.0f, -gy, zf);
        }
        glVertex3f(-1.0f, -gy, zf);
        glVertex3f( 1.0f, -gy, zf);
        glColor4f(top[0], top[1], top[2], 1.0f);
        glVertex3f( 1.0f,  gy, zf);
        glVertex3f(-1.0f,  gy, zf);
        if (gy < 1.0f) {
            glVertex3f(-1.0f, gy, zf);   glVertex3f(1.0f, gy, zf);
            glVertex3f( 1.0f, 1.0f, zf); glVertex3f(-1.0f, 1.0f, zf);
        }
    glEnd();

    glMatrixMode(GL_PROJECTION); glPopMatrix();
    glMatrixMode(GL_MODELVIEW);  glPopMatrix();

    glPopAttrib();
}

/* ---------------------------------------------------------------------------
 * Backdrop panorama placement -- ROM-derived, FUN_8c02eaac
 *
 * The `.abd` panorama mesh is flat: every POIN vertex sits at z = 0, and the
 * file's own BACK triple is literally that extent (3072 wide, top, bottom --
 * BACK.x is exactly 3072.0 in all 63 `.abd` files on CD1). It is not a
 * cylinder and not world geometry; it is a 2D strip the engine scrolls across
 * the screen. The rule was read out of the ROM, not guessed:
 *
 *   FUN_8c0b9a24 (loader)  stores the parsed object in _DAT_8c2050e0 and the
 *                          BACK floats in _DAT_8c2050c0/c4/c8, then calls
 *   FUN_8c02e5cc (setup)   which pre-scales the vertices to the live viewport
 *                          and precomputes pixels-per-radian, and
 *   FUN_8c04dc12 (frame)   which calls
 *   FUN_8c02eaac (draw)    -- this function's model -- when a backdrop is
 *                          loaded, and clears to a flat colour when not.
 *
 * FUN_8c02e5cc, disassembled at 0x8c02e5cc:
 *     ppr    = viewport_w * 6.0 / 2pi        -> _DAT_8c2050e4
 *     poin.x *= viewport_w / 512.0
 *     poin.y *= viewport_h / 384.0
 * so the artwork is authored against a 512x384 reference screen, the strip is
 * 3072 = 6 x 512 wide, and 6 screens make one full turn -- i.e. exactly 2pi of
 * yaw maps onto exactly the strip's width, and the reference horizontal FOV is
 * 60 degrees. The viewport width cancels out of the angle mapping entirely,
 * which is why this port can work in the 512x384 reference space and stay
 * resolution-independent.
 *
 * FUN_8c02eaac, disassembled at 0x8c02eaac:
 *     pitch = -cam[0x90]; yaw = -cam[0x94]; roll = -cam[0x98]
 *     if (pitch >  pi/2) { pitch =  pi - pitch; roll += pi; }
 *     if (pitch < -pi/2) { pitch = -pi - pitch; roll += pi; }
 *     s = sinf(roll); c = cosf(roll)
 *     hoff = (int)(ppr * (2pi + yaw)) % (int)strip_width      [truncated ints]
 *     voff = sinf(pitch) * C*F/(C+F)
 *     per vertex:  X = poin.x + hoff;  Y = voff - poin.y
 *                  screen = center + (X*c + Y*s, Y*c - X*s)
 * and the whole loop runs twice, the second pass shifted one strip width, so
 * the panorama wraps seamlessly.
 *
 * The two trig helpers were identified from their kernels, not assumed:
 * 0x8c1246f8 and 0x8c1243b8 both reduce to an octant dispatch over the two
 * polynomial kernels at 0x8c128990 (even, returns the Horner sum -> cos) and
 * 0x8c1289b0 (odd, multiplies the sum by r -> sin); the octant table of
 * 0x8c1243b8 is cos's. Neither contains an fdiv, so neither is tan.
 * FUN_8c123c94 returns r3 after the div1 chain, i.e. the remainder, not the
 * quotient -- the horizontal offset really is a modulo.
 *
 * C = 8000.0 (0x8c04d5f8, one of two constants FUN_8c04d58c picks between; the
 * other is 20000.0) is the backdrop's constant W -- FUN_8c02eaac writes C into
 * each output vertex and 1/C as its inverse-w. F = *0x8c23fcb0 is the camera's
 * focal length in pixels: FUN_8c04d58c computes the frustum from it as
 * 2*atan(0.5*viewport / F), so F = (h/2) / tan(fov_y/2). The C/(C+F) factor is
 * a ~5% shrink of the vertical shift; it is kept because it is what the ROM
 * does, not because the difference is visible. */
static void backdrop_bind_textures(BSPGSubObject *so)
{
    for (int i = 0; i < so->n_surfaces; i++) {
        BSPGSurface *sf = &so->surfaces[i];
        if (sf->tex_tried || sf->texture[0] == '\0') continue;
        sf->tex_tried = 1;
        char path[256];
        snprintf(path, sizeof(path), "HEADHUNTER\\TEXTURE\\%s.PVR", sf->texture);
        sf->vram = kmyTextureLoadFromAhf(path);
    }
}

static void render_backdrop_geometry(void)
{
    if (g_backdrop.subobj_count < 1 || !g_backdrop.subobjs) return;

    Camera *cam = camera_get_active();
    if (!cam) return;

    int win_w = 0, win_h = 0;
    kmyGetDisplayRegionSize(&win_w, &win_h);
    if (win_w <= 0 || win_h <= 0) return;

    const float PI     = 3.14159265358979f;
    const float TWO_PI = 6.28318530717959f;
    const float REF_W  = 512.0f;   /* 0x8c02e658 */
    const float REF_H  = 384.0f;   /* 0x8c02e65c */
    const float SCREENS_PER_TURN = 6.0f;  /* 0x8c02e648 */
    const float BACKDROP_W = getenv("HH_BACKDROP_8000") ? 8000.0f : asw_draw_distance();     /* (1998) */

    /* The ROM reads the three camera-instance rotation floats at +0x90/94/98
     * directly. The port's Camera keeps yaw/pitch as separate state that not
     * every camera mode writes, so derive them from the view direction, which
     * every mode does maintain. Forward is -Z (see AGENTS.md). */
    float fx = cam->target[0] - cam->pos[0];
    float fy = cam->target[1] - cam->pos[1];
    float fz = cam->target[2] - cam->pos[2];
    float flen = sqrtf(fx * fx + fy * fy + fz * fz);
    if (flen < 1e-6f) return;
    fx /= flen; fy /= flen; fz /= flen;

    float yaw   = atan2f(fx, -fz);
    float pitch = asinf(fy < -1.0f ? -1.0f : (fy > 1.0f ? 1.0f : fy));
    float roll  = -cam->roll;                /* cam->roll = cam+0x98 since (2001) */

    /* The ROM's gimbal fix-up, verbatim. */
    if (pitch >  PI * 0.5f) { pitch =  PI - pitch; roll += PI; }
    if (pitch < -PI * 0.5f) { pitch = -PI - pitch; roll += PI; }

    float sn = sinf(roll), cs = cosf(roll);

    float sx = (float)win_w / REF_W;          /* FUN_8c02e5cc's POIN pre-scale */
    float sy = (float)win_h / REF_H;
    float ppr = (float)win_w * SCREENS_PER_TURN / TWO_PI;
    float focal = ((float)win_h * 0.5f) * cam->proj[5];   /* (1697) = 1/tan(fov_y/2), auch unter einer Szenenbrennweite */
    /* (2019) The ROM only knows a 4:3 picture, where both scales are the same.
     * Taken from width and height separately the panorama was stretched in any
     * other window: 1.33 times too wide at 16:9 (and turning faster than the
     * houses), too tall in a narrow window.  One scale like the world's: by the
     * height, in a window narrower than 4:3 by the width.
     * HH_BACKDROP_STRETCH=1 = old. */
    float ps = 1.0f;                                       /* window pixels per DC pixel */
    if (!backdrop_stretch()) {
        float sw = (float)win_w / 640.0f, sh = (float)win_h / 480.0f;
        ps = sh;
        if (sw < sh) ps = sw;
        sx  = ps * 640.0f / REF_W;
        sy  = ps * 480.0f / REF_H;
        ppr = ps * 640.0f * SCREENS_PER_TURN / TWO_PI;
    }
    float strip_w = g_backdrop.back_floats[0] * sx;   /* = 6 * win_w */
    if (strip_w < 1.0f) return;

    /* Turning right must scroll the panorama left. The ROM gets that from the
     * sign of its own camera-rotation field (it negates cam[0x94]); here yaw
     * grows when the camera turns right, so the offset has to shrink. */
    int istrip = (int)strip_w;
    /* (1422) seit der Entspiegelung (661) lief das Panorama GEGEN die Welt:
     * 10 Grad Drehung schoben die Palme 70 px nach rechts, die Haeuser im
     * Panorama 100 px nach links.  HH_BACKDROP_DIR_OLD=1 = alt. */
    static int bdo = -1;
    if (bdo < 0) { const char *e = getenv("HH_BACKDROP_DIR_OLD"); bdo = (e && e[0] == '1'); }
    /* (1998) cam+0x94 is atan2(x, z), and the offset ppr * (2pi - that); with
     * the yaw taken here from -z that is pi + yaw.  Two savestates: strip at
     * 2890 for cam+0x94 = 1.5532, at 3173 for 1.0898, both to the pixel.
     * (1422) had the sense right but stood half a turn off.
     * HH_BACKDROP_HALF_OLD=1 = that. */
    static int half = -1;
    if (half < 0) { const char *e = getenv("HH_BACKDROP_HALF_OLD"); half = (e && e[0] == '1'); }
    int ioff   = bdo ? (int)(ppr * (TWO_PI - yaw)) : (int)(ppr * ((half ? TWO_PI : PI) + yaw));
    if (istrip <= 0) return;
    float hoff = (float)(ioff % istrip);
    if (getenv("HH_BACKDROP_TRACE")) {
        static int n = 0;
        if (n++ % 50 == 0) fprintf(stderr, "[backdrop] %dx%d Brennweite %.0f Massstab %.3f; Gier %.4f Neigung %.4f Rolle %.3f Versatz %.0f von %.0f (Blick %.3f %.3f %.3f)\n",
                                   win_w, win_h, focal, ps, yaw, pitch, roll, hoff, strip_w, fx, fy, fz);
    }

    float f0    = focal / ps;                              /* (2019) the shift in DC pixels, then scaled */
    float voff  = ps * sinf(pitch) * (BACKDROP_W * f0) / (BACKDROP_W + f0);

    float cx = (float)win_w * 0.5f, cy = (float)win_h * 0.5f;
    float half_w = cx, half_h = cy;

    glPushAttrib(GL_ENABLE_BIT | GL_CURRENT_BIT | GL_DEPTH_BUFFER_BIT |
                 GL_TEXTURE_BIT);
    glDisable(GL_LIGHTING);
    glDisable(GL_BLEND);
    glDisable(GL_CULL_FACE);
    glEnable(GL_TEXTURE_2D);

    /* Same depth discipline as the gradient: at the far plane, depth test on,
     * depth writes off, so nothing already drawn is overpainted. */
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(kmyDepthFn(GL_LEQUAL));
    glDepthMask(backdrop_far_old() ? GL_FALSE : GL_TRUE);
    const float sky_z = backdrop_ndc_z();
    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
    static int argb_old = -1;
    if (argb_old < 0) { const char *e = getenv("HH_BACKDROP_ARGB_OLD"); argb_old = (e && e[0] == '1'); }

    glMatrixMode(GL_PROJECTION); glPushMatrix(); glLoadIdentity();
    glMatrixMode(GL_MODELVIEW);  glPushMatrix(); glLoadIdentity();

    BSPGSubObject *sos = (BSPGSubObject *)g_backdrop.subobjs;
    for (int oi = 0; oi < g_backdrop.subobj_count; oi++) {
        BSPGSubObject *so = &sos[oi];
        if (so->poin_count == 0 || !so->poin_data) continue;
        backdrop_bind_textures(so);

        const float *uv = (const float *)so->uvve_data;
        int uv_count = so->uvve_count;

        for (int si = 0; si < so->n_surfaces; si++) {
            BSPGSurface *sf = &so->surfaces[si];
            if (!sf->sind || sf->n_corners == 0 || sf->n_strips == 0) continue;

            if (sf->vram) kmyBindTextureVRAM(sf->vram);
            else          glBindTexture(GL_TEXTURE_2D, 0);

            /* Pass 0 draws the strip where the offset puts it, pass 1 the
             * wrapped copy one strip width to the left -- the ROM runs its
             * whole vertex loop twice for exactly this reason. */
            for (int pass = 0; pass < 2; pass++) {
                float ho = hoff - (pass ? strip_w : 0.0f);
                int corner = 0;
                for (int st = 0; st < sf->n_strips; st++) {
                    int len = sf->strip_lens[st];
                    if (len < 3 || corner + len > sf->n_corners) {
                        corner += len;
                        continue;
                    }
                    glBegin(GL_TRIANGLE_STRIP);
                    for (int k = 0; k < len; k++) {
                        const uint16_t *t = &sf->sind[(corner + k) * 3];
                        int vi = t[0], ui = t[1];
                        if (vi >= so->poin_count) vi = 0;
                        /* (1361) the corner's third index is its colour
                         * (SIND triple, FUN_8c0b935c); the PVR modulates the
                         * texture with it.  LEILA_OUT (the licence sky) has
                         * NO texture, only ARGB ff00d8ff / ff000000 / ff002431
                         * -- the port drew it plain white.  HH_BACKDROP_ARGB_OLD=1
                         * = alt (white). */
                        if (!argb_old) {
                            int ai = t[2];
                            uint32_t c = (so->argb_data && ai < so->argb_count) ? so->argb_data[ai] : 0xffffffffu;
                            glColor4f((float)((c >> 16) & 0xff) / 255.0f, (float)((c >> 8) & 0xff) / 255.0f,
                                      (float)(c & 0xff) / 255.0f, 1.0f);
                        }

                        float px = so->poin_data[vi * 3 + 0] * sx;
                        float py = so->poin_data[vi * 3 + 1] * sy;

                        float X = px + ho;
                        float Y = voff - py;
                        float rx = X * cs + Y * sn;
                        float ry = Y * cs - X * sn;

                        if (uv && ui < uv_count)
                            glTexCoord2f(uv[ui * 2 + 0], uv[ui * 2 + 1]);
                        else
                            glTexCoord2f(0.0f, 0.0f);

                        glVertex3f((cx + rx) / half_w - 1.0f,
                                   1.0f - (cy + ry) / half_h,
                                   sky_z);
                    }
                    glEnd();
                    corner += len;
                }
            }
        }
    }

    glMatrixMode(GL_PROJECTION); glPopMatrix();
    glMatrixMode(GL_MODELVIEW);  glPopMatrix();
    glPopAttrib();
}

/* ── Vertexfarb-Cache fuer die BSPG-Levelgeometrie ────────────────────
 *
 * `render_bspg_geometry()` zeichnete das GANZE Kollisionsnetz je Bild im
 * Immediate Mode und rief dabei `hh_light_vertex()` **je Vertex je Bild**.
 * Gemessen (todo.md 555): dieser eine Aufruf kostete **34 ms je Bild** --
 * mehr als die Haelfte der Bildzeit, gegen 13 ms fuer das gesamte uebrige
 * Rendern. Die Bildrate lag bei 15 statt der eingestellten 30.
 *
 * Nichts daran ist bildabhaengig: die Levelgeometrie bewegt sich nicht,
 * die `LGTS`-Lichter auch nicht. Dieselbe Rechnung lieferte 60-mal je
 * Sekunde dasselbe Ergebnis. Der Cache rechnet sie **einmal** und wirft
 * sich weg, sobald sich der Beleuchtungszustand aendert -- den H-Taste-
 * Umschalter eingeschlossen, denn eine Kontrolle, die nichts umschaltet,
 * ist keine. */
static uint32_t *g_bspg_vcol;        /* eine Farbe je Vertex, flach */
static int       g_bspg_vcol_n;
static int       g_bspg_vcol_stamp = -1;   /* Zustand, fuer den er gilt */

/* Der Zustand, von dem die Farben abhaengen: ob unser Lichtmodell laeuft
 * und ob GL-Licht an ist. Aendert sich einer, gilt der Cache nicht mehr. */
static int bspg_light_stamp(void)
{
    return (hh_lighting_active() ? 1 : 0) | (kmyGetLightingEnabled() ? 2 : 0);
}

void bspg_invalidate_vertex_colours(void)
{
    free(g_bspg_vcol);
    g_bspg_vcol = NULL;
    g_bspg_vcol_n = 0;
    g_bspg_vcol_stamp = -1;
}

/* Baut den Cache, wenn er fehlt oder veraltet ist. Ergebnis: 1 wenn er
 * benutzbar ist. */
static int bspg_build_vertex_colours(void)
{
    int stamp = bspg_light_stamp();
    int total = 0, pi, si, vi, w = 0;

    if (g_bspg_vcol && g_bspg_vcol_stamp == stamp) return 1;
    bspg_invalidate_vertex_colours();
    if (!hh_lighting_active()) return 0;      /* nur der Lichtpfad cached */

    for (pi = 0; pi < g_bspg.coll_poly_count; pi++) {
        BspgCollPoly *cp = &g_bspg.coll_polys[pi];
        for (si = 0; si < cp->n_sub_polys; si++)
            if (cp->sub_polys[si].verts) total += cp->sub_polys[si].vert_count;
    }
    if (total <= 0) return 0;
    g_bspg_vcol = (uint32_t *)malloc((size_t)total * sizeof(uint32_t));
    if (!g_bspg_vcol) return 0;

    for (pi = 0; pi < g_bspg.coll_poly_count; pi++) {
        BspgCollPoly *cp = &g_bspg.coll_polys[pi];
        for (si = 0; si < cp->n_sub_polys; si++) {
            BspgSubPoly *sp = &cp->sub_polys[si];
            float *v0, *v1, *v2, ax, ay, az, bx, by, bz, nx, ny, nz, nlen, fn[3];
            if (!sp->verts) continue;
            if (sp->vert_count < 3) { w += sp->vert_count; continue; }
            v0 = sp->verts; v1 = sp->verts + 3; v2 = sp->verts + 6;
            ax = v1[0]-v0[0]; ay = v1[1]-v0[1]; az = v1[2]-v0[2];
            bx = v2[0]-v0[0]; by = v2[1]-v0[1]; bz = v2[2]-v0[2];
            nx = ay*bz - az*by; ny = az*bx - ax*bz; nz = ax*by - ay*bx;
            nlen = sqrtf(nx*nx + ny*ny + nz*nz);
            if (nlen > 1e-6f) { nx /= nlen; ny /= nlen; nz /= nlen; }
            fn[0] = nx; fn[1] = ny; fn[2] = nz;
            for (vi = 0; vi < sp->vert_count; vi++, w++)
                g_bspg_vcol[w] = hh_light_vertex(0xFFB8BDC7u, sp->verts + vi * 3,
                                                 fn, &HH_SHADE_DEFAULT);
        }
    }
    g_bspg_vcol_n = total;
    g_bspg_vcol_stamp = stamp;
    fprintf(stderr, "[bspg] Vertexfarben einmal berechnet: %d Vertices "
            "in %d Polygonen\n", total, g_bspg.coll_poly_count);
    return 1;
}

/* `HH_BSPGCOL_TEST=1` -- belegt, dass der Cache dieselben Farben liefert
 * wie die Rechnung je Bild. Ein Cache, der schneller ist und anders
 * aussieht, ist keine Beschleunigung, sondern ein Bug mit guter Messung. */
void bspg_vcol_selftest(void)
{
    int pi, si, vi, w = 0, checked = 0, diff = 0;
    if (!getenv("HH_BSPGCOL_TEST")) return;
    if (!hh_lighting_active()) {
        fprintf(stderr, "[bspgcol-test] keine LGTS-Lichter aktiv -- Arm faellt aus\n");
        return;
    }
    if (!bspg_build_vertex_colours()) {
        /* Zwei ganz verschiedene Gruende, und der eine ist langweilig:
         * ohne geladene Kollisionsgeometrie gibt es nichts zu faerben --
         * das ist ein ausfallender Arm, kein Fehler. Vorher hiess beides
         * "ABWEICHUNG", und ein Lauf im falschen Archiv sah aus wie ein
         * kaputter Cache. */
        int total = 0, p2, s2;
        for (p2 = 0; p2 < g_bspg.coll_poly_count; p2++)
            for (s2 = 0; s2 < g_bspg.coll_polys[p2].n_sub_polys; s2++)
                if (g_bspg.coll_polys[p2].sub_polys[s2].verts)
                    total += g_bspg.coll_polys[p2].sub_polys[s2].vert_count;
        if (total <= 0)
            fprintf(stderr, "[bspgcol-test] %d Polygone, %d Vertices -- keine "
                    "Kollisionsgeometrie geladen, Arm faellt aus\n",
                    g_bspg.coll_poly_count, total);
        else
            fprintf(stderr, "[bspgcol-test] ABWEICHUNG: %d Vertices da, Cache "
                    "liess sich trotzdem nicht bauen (malloc?)\n", total);
        return;
    }
    for (pi = 0; pi < g_bspg.coll_poly_count; pi++) {
        BspgCollPoly *cp = &g_bspg.coll_polys[pi];
        for (si = 0; si < cp->n_sub_polys; si++) {
            BspgSubPoly *sp = &cp->sub_polys[si];
            float *v0, *v1, *v2, ax, ay, az, bx, by, bz, nx, ny, nz, nlen, fn[3];
            if (!sp->verts) continue;
            if (sp->vert_count < 3) { w += sp->vert_count; continue; }
            v0 = sp->verts; v1 = sp->verts + 3; v2 = sp->verts + 6;
            ax = v1[0]-v0[0]; ay = v1[1]-v0[1]; az = v1[2]-v0[2];
            bx = v2[0]-v0[0]; by = v2[1]-v0[1]; bz = v2[2]-v0[2];
            nx = ay*bz - az*by; ny = az*bx - ax*bz; nz = ax*by - ay*bx;
            nlen = sqrtf(nx*nx + ny*ny + nz*nz);
            if (nlen > 1e-6f) { nx /= nlen; ny /= nlen; nz /= nlen; }
            fn[0] = nx; fn[1] = ny; fn[2] = nz;
            for (vi = 0; vi < sp->vert_count; vi++, w++) {
                uint32_t live = hh_light_vertex(0xFFB8BDC7u, sp->verts + vi * 3,
                                                fn, &HH_SHADE_DEFAULT);
                checked++;
                if (w < g_bspg_vcol_n && g_bspg_vcol[w] != live) diff++;
            }
        }
    }
    fprintf(stderr, "[bspgcol-test] %d Vertices geprueft, %d Farben abweichend; "
            "Cachegroesse %d, Laufindex %d\n", checked, diff, g_bspg_vcol_n, w);
    fprintf(stderr, "[bspgcol-test] %s\n",
            (diff == 0 && w == g_bspg_vcol_n && checked > 0)
            ? "in Ordnung (0 Abweichungen)" : "FEHLER");

    /* Kontrolle: nach dem Verwerfen muss er wirklich weg sein -- sonst
     * misst der Levelwechsel nichts. */
    bspg_invalidate_vertex_colours();
    fprintf(stderr, "[bspgcol-test] Kontrolle nach Verwerfen: Cachegroesse %d %s\n",
            g_bspg_vcol_n, g_bspg_vcol_n == 0 ? "(in Ordnung)" : "(FEHLER)");
}

/* (1449) The sky, from the renderer's pre-translucent hook: after the opaque
 * lists (so it only fills what nothing opaque claimed), before the
 * translucent ones (so they blend over it instead of being painted over). */
int asw_backdrop_late(void)
{
    static int late = -1;
    if (late < 0) { const char *e = getenv("HH_BACKDROP_LATE"); late = (e && e[0] == '1'); }
    return late;
}

/* (2069) The sky is fogged like any surface, at its depth W, unless its surface
 * carries NFOG (0x8c02efe0: `tst #64` -> FogControl "none"); the gradient takes
 * the first surface's flags (0x8c02e916).  14 of the 16 .ABD files have the tag;
 * BACKDROP_NIGHT has not, and the night docks' fog is complete at 8000 = its W:
 * a plain sky in the fog's colour.  One blended layer at the sky's own depth.
 * HH_BACKDROP_FOG_OLD=1 = never fogged, as before. */
static void render_backdrop_fog(void)
{
    static int old = -1;
    if (old < 0) { const char *e = getenv("HH_BACKDROP_FOG_OLD"); old = e && e[0] == '1'; }
    if (old || g_backdrop.subobj_count < 1 || !g_backdrop.subobjs || !kmyFogEnabled()) return;
    const BSPGSubObject *so = (const BSPGSubObject *)g_backdrop.subobjs;
    if (so->n_surfaces < 1 || so->surfaces[0].nofog) return;
    float f = kmyFogTableLookup(asw_draw_distance()), c[3];
    if (f <= 0.0f) return;
    if (f > 1.0f) f = 1.0f;
    kmyGetFogColor(c);
    static float told = -1.0f;
    if (fabsf(told - f) > 0.05f) {
        told = f;
        fprintf(stderr, "[backdrop] ohne NFOG: Nebelanteil %.2f bei %.0f, Farbe (%.0f,%.0f,%.0f)\n",
                f, asw_draw_distance(), c[0] * 255.0f, c[1] * 255.0f, c[2] * 255.0f);
    }
    const float z = backdrop_ndc_z();
    glPushAttrib(GL_ENABLE_BIT | GL_CURRENT_BIT | GL_DEPTH_BUFFER_BIT | GL_COLOR_BUFFER_BIT);
    glDisable(GL_TEXTURE_2D); glDisable(GL_LIGHTING); glDisable(GL_CULL_FACE); glDisable(GL_ALPHA_TEST);
    glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glEnable(GL_DEPTH_TEST); glDepthFunc(kmyDepthFn(GL_LEQUAL)); glDepthMask(GL_FALSE);
    glMatrixMode(GL_PROJECTION); glPushMatrix(); glLoadIdentity();
    glMatrixMode(GL_MODELVIEW);  glPushMatrix(); glLoadIdentity();
    glColor4f(c[0], c[1], c[2], f);
    glBegin(GL_QUADS);
        glVertex3f(-1.0f, -1.0f, z); glVertex3f(1.0f, -1.0f, z);
        glVertex3f( 1.0f,  1.0f, z); glVertex3f(-1.0f, 1.0f, z);
    glEnd();
    glMatrixMode(GL_PROJECTION); glPopMatrix();
    glMatrixMode(GL_MODELVIEW);  glPopMatrix();
    glPopAttrib();
}

void render_backdrop_sky(void)
{
    render_backdrop_gradient();
    render_backdrop_geometry();
    render_backdrop_fog();
}

void render_bspg_geometry(void)
{
    /* The sky goes down first, behind everything else: the BCOL gradient
     * fills the frame, then the panorama strip lands on top of it.
     * (1449) Normally from the pre-translucent hook (render_backdrop_sky);
     * HH_BACKDROP_LATE=1 = here, after the translucent lists, as before. */
    if (asw_backdrop_late()) render_backdrop_sky();

    if (g_bspg.coll_poly_count <= 0 || !g_bspg.coll_polys) return;
    /* (1140) The DC never draws its collision mesh.  This solid grey pass
     * dates from before the port drew the real level geometry (1f7062d);
     * since then it sits under the visual mesh -- and where a collision
     * hull is a coarse box round a detailed model (S37_39_MALL_SEWER: the
     * grating by the ladder) it is drawn AFTER the contexts with depth
     * writes and covers the real model in flat grey.  Off by default;
     * HH_BSPG_SOLID=1 = alt (and a debugging view of the GBSP hulls). */
    {   static int solid = -1;
        if (solid < 0) { const char *e = getenv("HH_BSPG_SOLID"); solid = (e && e[0] == '1'); }
        if (!solid) return;
    }

    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_TRUE);
    glDisable(GL_TEXTURE_2D);
    glDisable(GL_BLEND);

    /* GL_LIGHTING is disabled after each deferred context flush.
       Re-enable it here so the H-key toggle applies to level geometry too. */
    /* Our own model and the fixed-function GL light are mutually exclusive:
     * GL_LIGHTING would modulate the colours we just computed, shading the
     * result twice. Ours wins when the level actually has LGTS lights. */
    int use_gl_light = kmyGetLightingEnabled() && !hh_lighting_active();
    if (use_gl_light) {
        glEnable(GL_LIGHTING);
        glEnable(GL_LIGHT0);
        glEnable(GL_NORMALIZE);
        glEnable(GL_COLOR_MATERIAL);
        glColorMaterial(GL_FRONT_AND_BACK, GL_AMBIENT_AND_DIFFUSE);
    }

    int cached = bspg_build_vertex_colours();
    int cursor = 0;

    for (int pi = 0; pi < g_bspg.coll_poly_count; pi++) {
        BspgCollPoly *cp = &g_bspg.coll_polys[pi];
        for (int si = 0; si < cp->n_sub_polys; si++) {
            BspgSubPoly *sp = &cp->sub_polys[si];
            if (!sp->verts) continue;
            if (sp->vert_count < 3) { cursor += sp->vert_count; continue; }

            float *v0 = sp->verts, *v1 = sp->verts + 3, *v2 = sp->verts + 6;
            float ax = v1[0]-v0[0], ay = v1[1]-v0[1], az = v1[2]-v0[2];
            float bx = v2[0]-v0[0], by = v2[1]-v0[1], bz = v2[2]-v0[2];
            float nx = ay*bz - az*by, ny = az*bx - ax*bz, nz = ax*by - ay*bx;
            float nlen = sqrtf(nx*nx + ny*ny + nz*nz);
            if (nlen > 1e-6f) { nx /= nlen; ny /= nlen; nz /= nlen; }
            glNormal3f(nx, ny, nz);

            /* The level's real LGTS lights (src/lighting.c, the ROM's own
             * model). This is where they matter most: a level is mostly BSPG
             * geometry, and the 89 omni lights of E3_MALL_GARAGE only mean
             * anything on a path that varies per POSITION -- the two fallbacks
             * below vary only with the surface's facing, so a room full of
             * point lights shaded identically everywhere.
             *
             * Per-vertex, not per-polygon: the whole point of omni lights is
             * that a long floor slab is bright under a lamp and dark between
             * two. The normal is the face normal, which is correct here --
             * BSPG collision polys are flat by construction. */
            if (hh_lighting_active()) {
                float fn[3] = { nx, ny, nz };
                if (cached) {
                    /* Der schnelle Weg: die Farben stehen schon. */
                    glBegin(GL_TRIANGLE_FAN);
                    for (int vi = 0; vi < sp->vert_count; vi++) {
                        uint32_t c = g_bspg_vcol[cursor + vi];
                        glColor4ub((c >> 16) & 0xFF, (c >> 8) & 0xFF, c & 0xFF, 0xFF);
                        glVertex3fv(sp->verts + vi * 3);
                    }
                    glEnd();
                    cursor += sp->vert_count;
                    continue;
                }
                glBegin(GL_TRIANGLE_FAN);
                for (int vi = 0; vi < sp->vert_count; vi++) {
                    const float *vp = sp->verts + vi * 3;
                    /* HH_SHADE_DEFAULT is correct here, not a fallback: OBLI
                     * appears in 0 of the 91 .ASW files. Level geometry has no
                     * per-model shading constants to read, so the corpus modes
                     * are the only values that exist for it. (The 27-tag
                     * dispatch is shared with .AOB, which is why the BSPG
                     * sub-object parser has an OBLI case that never fires.) */
                    uint32_t c = hh_light_vertex(0xFFB8BDC7u, vp, fn, &HH_SHADE_DEFAULT);
                    glColor4ub((c >> 16) & 0xFF, (c >> 8) & 0xFF, c & 0xFF, 0xFF);
                    glVertex3fv(vp);
                }
                glEnd();
                cursor += sp->vert_count;
                continue;
            }
            cursor += sp->vert_count;

            if (use_gl_light) {
                /* GL lighting modulates glColor; use a neutral base */
                glColor4f(0.72f, 0.74f, 0.78f, 1.0f);
            } else {
                /* Manual hemisphere shading: sun from upper-right-front (H off) */
                float diff = nx * 0.577f + ny * 0.577f + nz * 0.577f;
                if (diff < 0) diff = -diff;
                float sh = 0.35f + 0.65f * diff;
                glColor4f(0.72f * sh, 0.74f * sh, 0.78f * sh, 1.0f);
            }

            glBegin(GL_TRIANGLE_FAN);
            for (int vi = 0; vi < sp->vert_count; vi++)
                glVertex3fv(sp->verts + vi * 3);
            glEnd();
        }
    }

    if (use_gl_light) {
        glDisable(GL_LIGHTING);
        glDisable(GL_COLOR_MATERIAL);
        glDisable(GL_NORMALIZE);
    }

    glEnable(GL_TEXTURE_2D);
}

void render_bspg_collision(void)
{
    if (!g_show_collision) return;
    if (g_bspg.coll_poly_count <= 0 || !g_bspg.coll_polys)
        return;

    glDisable(GL_TEXTURE_2D);
    glDisable(GL_DEPTH_TEST);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glColor4f(0.0f, 1.0f, 0.4f, 0.6f);
    glLineWidth(1.0f);

    for (int pi = 0; pi < g_bspg.coll_poly_count; pi++) {
        BspgCollPoly *cp = &g_bspg.coll_polys[pi];
        for (int si = 0; si < cp->n_sub_polys; si++) {
            BspgSubPoly *sp = &cp->sub_polys[si];
            if (sp->vert_count < 2 || !sp->verts) continue;
            glBegin(GL_LINE_LOOP);
            for (int vi = 0; vi < sp->vert_count; vi++) {
                float x = sp->verts[vi * 3 + 0];
                float y = sp->verts[vi * 3 + 1];
                float z = sp->verts[vi * 3 + 2];
                glVertex3f(x, y, z);
            }
            glEnd();
        }
    }

    glEnable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
}

int asw_info(const char *path, AswInfo *info)
{
    memset(info, 0, sizeof(*info));
    if (!game_ahf_find_entry(path)) return -1;
    int file_size = game_ahf_entry_size();
    const uint8_t *data = (const uint8_t *)game_ahf_entry_data();
    if (!data || file_size < 12) return -2;

    int offset = 0;
    int tag_count = 0;

    while (offset + 4 <= file_size && tag_count < 2000) {
        uint32_t tag;
        memcpy(&tag, data + offset, 4);
        offset += 4;
        switch (tag) {
        case TAG_WRLD: break;
        case TAG_VERS:
            if (offset + 4 <= file_size) {
                memcpy(info->version, data + offset, 4);
                info->version[4] = '\0';
                offset += 4;
            }
            break;
        case TAG_OBJS: break;
        case TAG_GNDO: break;
        case TAG_NAME:
            offset = parse_name_tag(data, offset, file_size, info->name, sizeof(info->name));
            break;
        case TAG_OBJE: info->object_count++; break;
        case TAG_3DTM: offset += 48; break;
        case TAG_EEOF: case TAG_EOF_: case TAG_DATA: goto done_info;
        default: break;
        }
    }
done_info:
    return 0;
}

GameObject *asw_parse_obje(const uint8_t *data, int size, const char *name)
{
    (void)data;
    (void)size;
    ObjectManager *mgr = objman_get_global();
    if (!mgr) return NULL;
    GameObject *obj = objman_alloc(mgr);
    if (!obj) return NULL;
    if (name) {
        strncpy(obj->name, name, sizeof(obj->name) - 1);
    }
    obj->data_tag = TAG_OBJE;
    return obj;
}

/* cani_loader.c — `.AOA` camera-path variant (`CANI` blocks).
 *
 * Follows the tag-dispatch loop of the real DC loader `FUN_8c037828`, whose
 * 4-entry literal tag table (recovered from raw ROM at vaddr 0x8c133984) is
 * { "AOA_", "CANI", "EOA_", "EOF_" }. The DC treats any other tag as a fatal
 * error ("ERROR: In Camera Animation file..."), i.e. this is a strict,
 * validated format — so this parser refuses unknown tags too rather than
 * trying to resynchronize.
 *
 * Validated against all 41 real `CAMERAANIMATION` .AOA files under assets/:
 * 41/41 parse byte-exact, landing on `EOF_` with only the trailing
 * USRN/USRC/FIGG authoring-tool metadata left over (22 or 26 bytes).
 */

#include "cani_loader.h"
#include "vfs.h"
#include "camera.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint32_t rd_u32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static uint16_t rd_u16(const uint8_t *p) {
    return (uint16_t)((uint32_t)p[0] | ((uint32_t)p[1] << 8));
}
static float rd_f32(const uint8_t *p) {
    uint32_t v = rd_u32(p);
    float f;
    memcpy(&f, &v, sizeof(f));
    return f;
}

int cani_parse_memory(const uint8_t *data, int size, const char *name, CaniPath *out)
{
    if (!data || !out || size < 12) return -1;
    memset(out, 0, sizeof(*out));
    if (name) snprintf(out->path, sizeof(out->path), "%s", name);

    if (memcmp(data, "AOA_", 4) != 0) return -2;

    /* The 4-byte field between the magic and the first tag. `docs/formats.md`
     * recorded this as "non-zero in camera files (meaning not established —
     * possibly a byte length/offset)". Resolved 2026-07-25 across all 41 real
     * files: it is the offset of the `EOA_` tag that terminates the FIRST
     * CANI block, minus 4 — equivalently `10 + first_block_key_count * 24`,
     * i.e. a byte count measured from just past the magic. Verified by
     * checking the tag actually sitting at `header_field + 4` in every file:
     * `EOA_` in 41 of 41. Stored for completeness; the parser deliberately
     * does NOT seek by it, since walking the tag stream validates far more of
     * the file than trusting a single offset would. */
    out->header_field = rd_u32(data + 4);

    int pos = 8;
    while (pos + 4 <= size) {
        const uint8_t *tag = data + pos;
        pos += 4;

        if (memcmp(tag, "CANI", 4) == 0) {
            if (pos + 2 > size) return -3;
            int n = rd_u16(data + pos);
            pos += 2;
            if ((long)pos + (long)n * 24 > (long)size) return -4;

            if (out->block_count >= CANI_MAX_BLOCKS) {
                fprintf(stderr, "[cani] %s: more than %d blocks, ignoring the rest\n",
                        out->path, CANI_MAX_BLOCKS);
                pos += n * 24;
                continue;
            }
            CaniBlock *b = &out->blocks[out->block_count];
            b->key_count = n;
            b->keys = NULL;
            if (n > 0) {
                b->keys = (CaniKey *)calloc((size_t)n, sizeof(CaniKey));
                if (!b->keys) { cani_free(out); return -5; }
                for (int i = 0; i < n; i++) {
                    const uint8_t *r = data + pos + i * 24;
                    for (int k = 0; k < 3; k++) {
                        b->keys[i].raw_pos[k] = rd_f32(r + k * 4);
                        b->keys[i].raw_rot[k] = rd_f32(r + 12 + k * 4);
                    }
                }
            }
            out->block_count++;
            pos += n * 24;

        } else if (memcmp(tag, "EOA_", 4) == 0) {
            /* Ends the current block; the loop simply continues, since a file
             * may hold several blocks back to back. */
            continue;

        } else if (memcmp(tag, "EOF_", 4) == 0) {
            /* Anything after this is USRN/USRC/FIGG authoring-tool metadata
             * (developer username / machine name), not gameplay data — the
             * same trailing pattern `.AGD` files carry. Deliberately ignored. */
            break;

        } else if (memcmp(tag, "AOA_", 4) == 0) {
            /* The DC reads 4 more bytes here and, gated on a debug/build flag,
             * calls a side function. Never observed triggered in any real file
             * (all 41 go straight from the outer header to CANI), so this
             * mirrors only the byte skip. */
            pos += 4;

        } else {
            fprintf(stderr, "[cani] %s: unknown tag '%.4s' at offset %d\n",
                    out->path, (const char *)tag, pos - 4);
            cani_free(out);
            return -6;
        }
    }

    if (out->block_count == 0) { cani_free(out); return -7; }
    return 0;
}

int cani_parse(const char *path, CaniPath *out)
{
    if (!path || !out) return -1;
    FILE *f = hh_fopen(path, "rb");
    if (!f) return -8;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return -9; }
    long size = ftell(f);
    if (size <= 0) { fclose(f); return -9; }
    rewind(f);

    uint8_t *buf = (uint8_t *)malloc((size_t)size);
    if (!buf) { fclose(f); return -10; }
    size_t got = fread(buf, 1, (size_t)size, f);
    fclose(f);
    if (got != (size_t)size) { free(buf); return -11; }

    int ret = cani_parse_memory(buf, (int)size, path, out);
    free(buf);
    return ret;
}

void cani_free(CaniPath *out)
{
    if (!out) return;
    for (int i = 0; i < CANI_MAX_BLOCKS; i++) {
        free(out->blocks[i].keys);
        out->blocks[i].keys = NULL;
        out->blocks[i].key_count = 0;
    }
    out->block_count = 0;
}

int cani_pick_block(const CaniPath *p, int hz)
{
    if (!p || p->block_count <= 0) return -1;
    if (p->block_count == 1) return 0;

    /* Real files store the same move twice: a longer take and a shorter one,
     * length ratio 1.2002–1.2143 across all 64 corpus files. `hz` is the
     * display refresh rate — 60 picks the long take, 50 the short one.
     *
     * Ground truth (2026-08-07): the DC does exactly this selection at LOAD
     * time, in FUN_8c037828 — on the outer `AOA_` header it reads the u32 at
     * offset 4 and, iff the video-standard flag DAT_8c149f5c is 0 (= 50 Hz),
     * seeks forward by that many bytes, skipping the whole first block. So
     * only ever ONE block reaches memory. See docs/formats.md's CANI section.
     *
     * `hz` here is the VIDEO STANDARD (60/50), which is what picks the take --
     * not the playback rate. The rates are 30/25: FUN_8c037afc does consume one
     * record per call and its chain does end in the once-per-frame body, but
     * that body runs every second vblank (`_kmSetWaitVsyncCount(2)`), so a
     * "displayed frame" arrives 30 times a second on a 60 Hz set. See
     * cani_play_start's comment for the full chain.
     *
     * Pick by length rather than by index, so the mapping still holds if a
     * file ever stores the two takes the other way round. */
    int longest = 0, shortest = 0;
    for (int i = 1; i < p->block_count; i++) {
        if (p->blocks[i].key_count > p->blocks[longest].key_count)  longest = i;
        if (p->blocks[i].key_count < p->blocks[shortest].key_count) shortest = i;
    }
    return (hz <= 50) ? shortest : longest;
}

void cani_key_to_engine(const CaniKey *k, float out_pos[3], float out_rot[3])
{
    if (!k) return;
    /* File order is (X, Z, Y) — see the CaniKey comment in cani_loader.h for
     * how that was established against real level coordinates. */
    if (out_pos) {
        out_pos[0] = k->raw_pos[0];
        out_pos[1] = k->raw_pos[2];
        out_pos[2] = k->raw_pos[1];
    }
    if (out_rot) memcpy(out_rot, k->raw_rot, sizeof(float) * 3);
}

/* Shortest-arc interpolation between two angles in radians. Yaw is stored
 * wrapped to [-pi, pi], so a move passing through the wrap point would
 * otherwise spin the camera almost all the way around instead of taking the
 * short step across it. */
static float lerp_angle(float a, float b, float f)
{
    const float TWO_PI = 6.28318530717958647692f;
    float d = b - a;
    while (d >  3.14159265358979323846f) d -= TWO_PI;
    while (d < -3.14159265358979323846f) d += TWO_PI;
    return a + d * f;
}

int cani_sample(const CaniPath *p, int block, float t,
                float out_pos[3], float out_rot[3])
{
    if (!p || block < 0 || block >= p->block_count) return -1;
    const CaniBlock *b = &p->blocks[block];
    if (b->key_count <= 0 || !b->keys) return -2;

    if (t < 0.0f) t = 0.0f;
    if (t > 1.0f) t = 1.0f;

    if (b->key_count == 1) {
        cani_key_to_engine(&b->keys[0], out_pos, out_rot);
        return 0;
    }

    float fpos = t * (float)(b->key_count - 1);
    int   i0   = (int)fpos;
    if (i0 >= b->key_count - 1) i0 = b->key_count - 2;
    int   i1   = i0 + 1;
    float f    = fpos - (float)i0;

    float p0[3], r0[3], p1[3], r1[3];
    cani_key_to_engine(&b->keys[i0], p0, r0);
    cani_key_to_engine(&b->keys[i1], p1, r1);

    for (int k = 0; k < 3; k++) {
        if (out_pos) out_pos[k] = p0[k] + (p1[k] - p0[k]) * f;
        if (out_rot) out_rot[k] = lerp_angle(r0[k], r1[k], f);
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* Playback: driving the active camera along a loaded path             */
/* ------------------------------------------------------------------ */

static const CaniPath *g_play_path   = NULL;
static int             g_play_block  = 0;
static int             g_play_loop   = 0;
static float           g_play_time   = 0.0f;   /* seconds since start */
static float           g_play_length = 0.0f;   /* seconds for the whole take */
static int             g_play_prev_type = -1;  /* camera type to restore */

int cani_play_active(void) { return g_play_path != NULL; }

/* Turn (roll, pitch, yaw) into a look-at target one unit ahead of `pos`.
 *
 * The engine's camera is a look-at camera (`camera_look_at`/`mat4_look_at`),
 * while CANI stores an orientation, so the two have to be bridged. This uses
 * the same yaw/pitch->direction convention `camera_update`'s
 * CAMERA_FIRST_PERSON case already uses (`dir = [cos(pitch)*sin(yaw),
 * sin(pitch), cos(pitch)*cos(yaw)]`), so a CANI-driven camera and a
 * first-person camera agree on what a given angle pair means.
 *
 * Roll is deliberately dropped: it is exactly 0.0 in 74.5% of all 60483 real
 * keyframes and never exceeds 0.125 rad (~7 deg) in the rest, and a look-at
 * camera has no roll input without also synthesizing an up vector. Applying
 * it would mean reconstructing the full basis for an effect that is near-zero
 * everywhere in the shipped data. */
static void rot_to_target(const float pos[3], const float rot[3], float out[3])
{
    /* (447) Das Gieren ist NEGATIV zu nehmen. Bis (446) hatte die Ausrichtung
     * ueberhaupt keinen Verbraucher -- `cani_play_start()` wurde nie gerufen --,
     * also war der Kanal nie geprueft; belegt war nur die Position.
     *
     * Entschieden ohne Geschmacksurteil: fuer alle 47 Szenen, die sowohl eine
     * Kamerafahrt als auch `CHCK`-Akteurspositionen haben, wurde der Winkel
     * zwischen der Blickrichtung und der Richtung zum naechstgelegenen Akteur
     * gemessen, ueber alle 21 898 Datensaetze:
     *
     *     mit rot[2]:   Median 86,8°   innerhalb 30°: 19,8 %
     *     mit -rot[2]:  Median  8,4°   innerhalb 30°: 88,7 %
     *
     * und die negierte Fassung ist in 45 der 47 Szenen naeher. Eine Kamera,
     * die in 88,7 % der Zeit auf einen ihrer Akteure zeigt, ist die richtige;
     * eine, die im Median 87° daneben liegt, schaut an ihnen vorbei. */
    float pitch = rot[1], yaw = -rot[2];
    out[0] = pos[0] + cosf(pitch) * sinf(yaw);
    out[1] = pos[1] + sinf(pitch);
    out[2] = pos[2] + cosf(pitch) * cosf(yaw);
}

static int cani_camera_hook(Camera *cam, float dt)
{
    if (!cam || !g_play_path) return 0;

    g_play_time += dt;
    if (g_play_time >= g_play_length) {
        if (g_play_loop) {
            if (g_play_length > 0.0f)
                g_play_time = fmodf(g_play_time, g_play_length);
            else
                g_play_time = 0.0f;
        } else {
            /* Hold the final frame for this last update, then release the
             * camera — snapping back mid-move would be more jarring than
             * settling on the shot the path ends on. */
            g_play_time = g_play_length;
        }
    }

    float t = (g_play_length > 0.0f) ? (g_play_time / g_play_length) : 0.0f;
    float pos[3], rot[3];
    if (cani_sample(g_play_path, g_play_block, t, pos, rot) != 0) {
        cani_play_stop();
        return 0;
    }

    memcpy(cam->pos, pos, sizeof(float) * 3);
    rot_to_target(pos, rot, cam->target);
    cam->yaw   = rot[2];
    cam->pitch = rot[1];

    if (!g_play_loop && g_play_time >= g_play_length)
        cani_play_stop();

    return 1;   /* camera fully placed — skip the fallback orbit */
}

int cani_apply_to_camera(const CaniPath *p, int block, float t, Camera *cam)
{
    if (!p || !cam || block < 0 || block >= p->block_count) return -1;
    if (t < 0.0f) t = 0.0f;
    if (t > 1.0f) t = 1.0f;
    float pos[3], rot[3];
    if (cani_sample(p, block, t, pos, rot) != 0) return -2;
    memcpy(cam->pos, pos, sizeof(float) * 3);
    rot_to_target(pos, rot, cam->target);
    cam->yaw   = -rot[2];    /* dasselbe Vorzeichen wie in rot_to_target */
    cam->pitch = rot[1];
    /* (895) Steht die Kamera auf CAMERA_FOLLOW, rechnet camera_update() in
     * der Bildrunde das Auge NEU: pos = target + distance * (cp*sy, sp, cp*cy).
     * Dort meinen yaw/pitch die Lage des AUGES vom Ziel aus, also die
     * GEGENrichtung zum Blick. Mit der Blickrichtung darin landete das Auge
     * bei negativer Neigung UNTER dem Ziel und schaute nach oben (gas_cut09a:
     * -57,5 Grad Pfad, Bild zeigte das Vordach gegen den Himmel). Deshalb
     * hier: Ziel `distance` voraus, Winkel gespiegelt -- ein Verfolgerdurch-
     * lauf ergibt dann genau das CANI-Auge. HH_CANI_FOLLOW_OLD=1 = Kontrollarm. */
    static int follow_old = -1;
    if (follow_old < 0) { const char *e = getenv("HH_CANI_FOLLOW_OLD"); follow_old = (e && e[0] == '1'); }
    if (!follow_old && cam->type == CAMERA_FOLLOW) {
        float d = cam->distance > 1.0f ? cam->distance : 1.0f;
        float dir[3] = { cam->target[0] - pos[0], cam->target[1] - pos[1], cam->target[2] - pos[2] };
        for (int i = 0; i < 3; i++) cam->target[i] = pos[i] + dir[i] * d;
        cam->pitch = -rot[1];
        cam->yaw   = -rot[2] + 3.14159265f;
    }
    /* (447) Die Blickmatrix NEU BAUEN. `camera_update()` ist in dieser
     * Bildrunde schon gelaufen -- es setzt `cam->view` per `mat4_look_at`
     * aus `pos`/`target`. Wer danach nur `pos`/`target` schreibt, aendert
     * dieses Bild gar nichts; die Werte wirken erst im naechsten Bild, und
     * dort als EINGABE der Verfolgerkamera, die daraus einen Orbit um das
     * Cutscene-Ziel rechnet. Genau so sah es aus: der Blick aenderte sich,
     * aber er stand nie an der Stelle der Kamerafahrt. */
    {   /* (2001) 0x8c037bee: cam+0x98 = -rot[0] */
        float d[3] = { cam->target[0] - cam->pos[0], cam->target[1] - cam->pos[1], cam->target[2] - cam->pos[2] };
        camera_set_roll(cam, -rot[0], d);
    }
    camera_look_at(cam, cam->pos, cam->target, cam->up);
    return 0;
}

int cani_play_start(const CaniPath *p, int hz, int loop)
{
    if (!p || p->block_count <= 0) return -1;
    Camera *cam = camera_get_active();
    if (!cam) return -2;

    if (hz <= 0) hz = 60;
    int block = cani_pick_block(p, hz);
    if (block < 0) return -3;

    int keys = p->blocks[block].key_count;
    if (keys <= 0) return -4;

    g_play_path   = p;
    g_play_block  = block;
    g_play_loop   = loop;
    g_play_time   = 0.0f;
    /* The format encodes no duration of its own, but the block's identity IS
     * its rate: the two stored takes are the same move sampled one record per
     * *presented* frame, so the block chosen above fixes the playback rate and
     * the length follows from its key count.
     *
     * (440) BACK TO 30/25 — the 2026-08-07 change to 60/50 was wrong and made
     * every cutscene camera move run at double speed. That change argued "one
     * record per per-frame call, and the per-frame body runs at the display
     * rate", and never checked the second half. The game presents a new frame
     * every SECOND vblank: `FUN_8c0cdf20(mode, 1, 2)` calls
     * `_kmSetWaitVsyncCount(2)`, and all three boot paths in `FUN_8c04e7de`
     * (NTSC 0x31, PAL 0x7a, VGA 0x38) pass 2, as does `FUN_8c04c4d8()`. The
     * only `kmSetWaitVsyncCount(1)` in the whole ROM is inside the `.4XM` movie
     * player `FUN_8c09e904`, which restores 2 when the movie ends. 60/2 = 30,
     * 50/2 = 25. Independently: `FUN_8c016cec` picks the literals 30.0
     * (`0x8c016d2c`) and 25.0 (`0x8c016d34`) from the same `DAT_8c149f5c` flag
     * that selects the block. The "two takes agree on duration" check the old
     * comment cited is a 5:6 ratio test — it holds at 30/25 exactly as well as
     * at 60/50 and never discriminated between them. */
    g_play_length = (float)keys / ((block == cani_pick_block(p, 50)) ? 25.0f : 30.0f);

    if (g_play_prev_type < 0) g_play_prev_type = cam->type;
    camera_set_type(cam, CAMERA_CINEMATIC);
    camera_set_path_hook(cani_camera_hook);

    fprintf(stderr, "[cani] playing '%s' block %d (%d keys, %.2fs)%s\n",
            p->path, block, keys, g_play_length, loop ? " looping" : "");
    return 0;
}

void cani_play_stop(void)
{
    if (!g_play_path) return;
    g_play_path = NULL;
    camera_set_path_hook(NULL);

    Camera *cam = camera_get_active();
    if (cam && g_play_prev_type >= 0) camera_set_type(cam, g_play_prev_type);
    g_play_prev_type = -1;
}

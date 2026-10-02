/* seq_loader.c -- siehe seq_loader.h fuer das Byteformat und seine Herkunft. */

#include <math.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#include "seq_loader.h"
#include "ahf_manager.h"

static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }

static float rd32f(const uint8_t *p)
{
    uint32_t u = (uint32_t)p[0] | ((uint32_t)p[1] << 8)
               | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
    float f;
    memcpy(&f, &u, 4);
    return f;
}

int seq_parse(const uint8_t *data, int size, SeqSound *out)
{
    if (!data || !out || size < 4) return -1;
    memset(out, 0, sizeof(*out));

    int n = rd16(data);
    out->loop_restart = rd16(data + 2);
    int off = 4;

    if (n < 0 || n > SEQ_MAX_ENTRIES) return -1;
    out->entry_count = n;

    for (int i = 0; i < n; i++) {
        if (off + 1 > size) return -1;
        int len = data[off++];                 /* EINSCHLIESSLICH Nullbyte */
        if (len < 1 || off + len > size) return -1;

        int copy = len - 1;                    /* das Nullbyte nicht mitnehmen */
        if (copy > SEQ_MAX_NAME - 1) copy = SEQ_MAX_NAME - 1;
        memcpy(out->entries[i].sample, data + off, (size_t)copy);
        out->entries[i].sample[copy] = 0;
        off += len;

        /* ".wav" abschneiden, falls vorhanden -- der DC-Lader TRUNKIERT hier,
         * er haengt nichts an (docs/formats.md, Nachtrag 2026-07-23). */
        int sl = (int)strlen(out->entries[i].sample);
        if (sl > 4 && strcasecmp(out->entries[i].sample + sl - 4, ".wav") == 0)
            out->entries[i].sample[sl - 4] = 0;

        if (off + 10 > size) return -1;
        out->entries[i].duration    = rd16(data + off);      off += 2;
        out->entries[i].volume      = rd32f(data + off);     off += 4;
        out->entries[i].sample_loop = rd16(data + off);      off += 2;
        out->entries[i].pitch       = rd16(data + off);      off += 2;
    }
    return off;
}

int seq_load(const char *path, SeqSound *out)
{
    if (!path || !out) return 0;
    if (!game_ahf_find_entry(path)) return 0;
    int size = game_ahf_entry_size();
    const uint8_t *data = (const uint8_t *)game_ahf_entry_data();
    if (!data || size <= 0) return 0;
    return seq_parse(data, size, out) > 0;
}

float seq_total_seconds(const SeqSound *s)
{
    if (!s) return 0.0f;
    int t = 0;
    for (int i = 0; i < s->entry_count; i++) t += s->entries[i].duration;
    return (float)t / 10.0f;      /* duration ist in Zehntelsekunden */
}

/* ---------------------------------------------------------------------
 * Wiedergabe -- siehe seq_loader.h zur Herkunft (und zu dem, was fehlt)
 * --------------------------------------------------------------------- */

#include "positional_audio.h"

/* (637) The DC's own count.  8 "sufficed" only while event delivery was
 * deferred: with handlers running at once, S28_30_HQ_4's prop emitters
 * (API[375], twelve of them) come BEFORE the cutscene's sequences and the
 * pool at 8 handed the cutscene -1 for its last two. */
#define SEQ_MAX_PLAYING 32

typedef struct {
    int      active;
    SeqSound def;
    int      step;          /* laufender Eintrag                        */
    float    remain;        /* Restzeit dieses Schritts, in Sekunden    */
    float    pos[3];
    float    ref_dist, max_dist, gain;
    int      handle;        /* Emittergriff des laufenden Schritts, -1  */
    int      owner;         /* Objektplatz, an dem die Sequenz haengt, -1 */
} SeqVoice;

static SeqVoice s_voices[SEQ_MAX_PLAYING];
static int      s_started;

int seq_active_count(void)
{
    int n = 0;
    for (int i = 0; i < SEQ_MAX_PLAYING; i++) if (s_voices[i].active) n++;
    return n;
}

int seq_started_count(void) { return s_started; }

void seq_reset(void)
{
    for (int i = 0; i < SEQ_MAX_PLAYING; i++)
        if (s_voices[i].active && s_voices[i].handle >= 0)
            pos_audio_emitter_free(s_voices[i].handle);
    memset(s_voices, 0, sizeof(s_voices));
    s_started = 0;
}

/* Den Schritt `v->step` anwerfen. Ein Schritt ohne aufloesbares Sample ist
 * kein Fehler -- er laeuft seine Dauer stumm ab, genau wie ein Schritt, der
 * absichtlich `Misc\EmptySample` nennt (in RSCHECKB.SEQ ist der erste
 * Eintrag genau das: eine Pause von 0.4 Sekunden). */
static void seq_begin_step(SeqVoice *v)
{
    const SeqEntry *e = &v->def.entries[v->step];
    v->remain = (float)e->duration / 10.0f;
    v->handle = pos_audio_emitter_start(e->sample, v->pos[0], v->pos[1], v->pos[2],
                                        v->ref_dist, v->max_dist,
                                        v->gain * e->volume,
                                        e->sample_loop ? 1 : 0, 1);
    /* Ein nicht aufloesbares Sample ist im Spiel stumm und sonst folgenlos --
     * aber es einmal zu melden trennt "spielt nichts, weil Pause" von
     * "spielt nichts, weil die Datei in einem anderen Archiv liegt". */
    /* (821) Der Pitch des Schritts (Byte 6, +1..+3 im Korpus): ohne
     * Flagge 2 schreibt FUN_8c0d5204 ihn ins Pitch-Feld +0x3a des
     * Exemplars. Einheit wie (820) erschlossen: 1/1024 Oktave. */
    if (v->handle >= 0 && (int16_t)e->pitch != 0)
        pos_audio_emitter_set_pitch(v->handle, powf(2.0f, (float)(int16_t)e->pitch / 1024.0f));
    if (v->handle < 0)
        fprintf(stderr, "[seq] Schritt %d: '%s' nicht aufloesbar\n",
                v->step, e->sample);
    else if (v->owner >= 0)
        pos_audio_emitter_attach(v->handle, v->owner);
}

int seq_play_at(const SeqSound *s, float x, float y, float z,
                float ref_dist, float max_dist, float gain)
{
    if (!s || s->entry_count <= 0) return -1;
    for (int i = 0; i < SEQ_MAX_PLAYING; i++) {
        SeqVoice *v = &s_voices[i];
        if (v->active) continue;
        memset(v, 0, sizeof(*v));
        v->active = 1;
        v->def = *s;
        v->step = 0;
        v->pos[0] = x; v->pos[1] = y; v->pos[2] = z;
        v->ref_dist = ref_dist; v->max_dist = max_dist; v->gain = gain;
        v->handle = -1;
        v->owner  = -1;
        seq_begin_step(v);
        s_started++;
        return SEQ_HANDLE_BASE + i;
    }
    return -1;   /* alle Plaetze belegt -- 32, wie auf der DC */
}

void seq_stop(int handle)
{
    if (!seq_is_handle(handle)) return;          /* fremder Griff: nichts tun */
    int i = handle - SEQ_HANDLE_BASE;
    if (i < 0 || i >= SEQ_MAX_PLAYING) return;
    SeqVoice *v = &s_voices[i];
    if (!v->active) return;
    if (v->handle >= 0) pos_audio_emitter_free(v->handle);
    v->active = 0;
    v->handle = -1;
}

void seq_attach(int handle, int obj_handle)
{
    if (!seq_is_handle(handle)) return;
    int i = handle - SEQ_HANDLE_BASE;
    if (i < 0 || i >= SEQ_MAX_PLAYING) return;
    SeqVoice *v = &s_voices[i];
    if (!v->active) return;
    v->owner = obj_handle;
    if (v->handle >= 0) pos_audio_emitter_attach(v->handle, obj_handle);
}

void seq_tick(float dt)
{
    if (dt <= 0.0f) return;
    for (int i = 0; i < SEQ_MAX_PLAYING; i++) {
        SeqVoice *v = &s_voices[i];
        if (!v->active) continue;
        v->remain -= dt;
        if (v->remain > 0.0f) continue;

        if (v->handle >= 0) { pos_audio_emitter_free(v->handle); v->handle = -1; }
        v->step++;
        if (v->step >= v->def.entry_count) {
            /* `loop_restart` ist im ganzen Korpus 0 und wird deshalb NICHT
             * als Schleifenanweisung gedeutet -- eine Sequenz endet hier. */
            v->active = 0;
            continue;
        }
        seq_begin_step(v);
    }
}

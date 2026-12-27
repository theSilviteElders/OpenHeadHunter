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
    /* (1782) */
    int      held;          /* vom Skript angelegt: der Platz bleibt */
    int      playing;       /* satz+0x41 */
    int      loop;          /* satz+0x44: nach dem letzten Schritt von vorn */
    int      world;         /* raeumlich oder nicht (Typ 9/10) */
    int      layer;         /* satz+0x4a, -1 = der Klangmodus beim Start */
    float    vol_a;         /* satz+0x24; `gain` ist satz+0x28 */
    int      level;         /* (1934) from the level file (WSND) */
    float    pitch;         /* its own factor, 0 = none */
} SeqVoice;

static SeqVoice s_voices[SEQ_MAX_PLAYING];
static int      s_started;

int seq_active_count(void)
{
    int n = 0;
    for (int i = 0; i < SEQ_MAX_PLAYING; i++) if (s_voices[i].active && s_voices[i].playing) n++;
    return n;
}

int seq_started_count(void) { return s_started; }

static SeqVoice *voice_of(int handle);
static void seq_drop(int level_too)
{
    for (int i = 0; i < SEQ_MAX_PLAYING; i++) {
        SeqVoice *v = &s_voices[i];
        if (v->active && v->level && !level_too) continue;
        if (v->active && v->handle >= 0) pos_audio_emitter_free(v->handle);
        memset(v, 0, sizeof *v);
    }
    s_started = 0;
}
/* (1934) The script tables are reset AFTER the level file is read: its own
 * sequences stay; seq_level_clear() drops them before the next file. */
void seq_reset(void)       { seq_drop(0); }
void seq_level_clear(void) { seq_drop(1); }
/* A level sequence.  `start`: it plays from the next tick on -- not now, while the
 * file is read, or its first sample would take a numbered slot. */
void seq_set_level(int handle, float pitch, int start)
{
    SeqVoice *v = voice_of(handle);
    if (!v) return;
    v->level = 1; v->pitch = pitch;
    if (start) { v->playing = 1; v->step = -1; v->remain = 0.0f; }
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
                                        v->vol_a * v->gain * e->volume,
                                        e->sample_loop ? 1 : 0, v->world);
    if (v->handle >= 0 && v->layer >= 0) pos_audio_emitter_set_layer(v->handle, v->layer);
    /* Ein nicht aufloesbares Sample ist im Spiel stumm und sonst folgenlos --
     * aber es einmal zu melden trennt "spielt nichts, weil Pause" von
     * "spielt nichts, weil die Datei in einem anderen Archiv liegt". */
    /* (821) Der Pitch des Schritts (Byte 6, +1..+3 im Korpus): ohne
     * Flagge 2 schreibt FUN_8c0d5204 ihn ins Pitch-Feld +0x3a des
     * Exemplars. (1934) Einheit Cent, wie FUN_8c0d6e94 (Motor, Doppler). */
    if (v->handle >= 0 && ((int16_t)e->pitch != 0 || (v->pitch > 0.0f && v->pitch != 1.0f)))
        pos_audio_emitter_set_pitch(v->handle, powf(2.0f, (float)(int16_t)e->pitch / 1200.0f) * (v->pitch > 0.0f ? v->pitch : 1.0f));
    if (v->handle < 0)
        fprintf(stderr, "[seq] Schritt %d: '%s' nicht aufloesbar\n",
                v->step, e->sample);
    else if (v->owner >= 0)
        pos_audio_emitter_attach(v->handle, v->owner);
}

static int voice_new(const SeqSound *s, float x, float y, float z,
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
        v->world = 1; v->layer = -1; v->vol_a = 1.0f;
        return SEQ_HANDLE_BASE + i;
    }
    return -1;   /* alle Plaetze belegt -- 32, wie auf der DC */
}

static SeqVoice *voice_of(int handle)
{
    if (!seq_is_handle(handle)) return NULL;     /* fremder Griff: nichts tun */
    int i = handle - SEQ_HANDLE_BASE;
    if (i < 0 || i >= SEQ_MAX_PLAYING || !s_voices[i].active) return NULL;
    return &s_voices[i];
}

int seq_play_at(const SeqSound *s, float x, float y, float z,
                float ref_dist, float max_dist, float gain)
{
    int h = voice_new(s, x, y, z, ref_dist, max_dist, gain);
    seq_play(h);
    return h;
}

/* (1782) API[370]/[372] -> FUN_8c0d468a / FUN_8c0d4892: registered, silent. */
int seq_create(const SeqSound *s, float x, float y, float z,
               float ref_dist, float max_dist, float gain,
               int loop, int world, int layer)
{
    int h = voice_new(s, x, y, z, ref_dist, max_dist, gain);
    SeqVoice *v = voice_of(h);
    if (!v) return -1;
    v->held = 1; v->loop = loop != 0; v->world = world; v->layer = layer;
    if (v->gain < 0.0f) v->gain = 0.0f;
    return h;
}

/* (1782) API[369] -> FUN_8c0d4a32 with rec+0x4c set: step and timer to 0,
 * playing; nothing while it plays. */
void seq_play(int handle)
{
    SeqVoice *v = voice_of(handle);
    if (!v || v->playing) return;
    v->playing = 1;
    v->step = 0;
    if (getenv("HH_EMITTER_TRACE")) fprintf(stderr, "[emitter] START Sequenz %d '%s' (%d Schritte)\n",
                                            handle - SEQ_HANDLE_BASE, v->def.entries[0].sample, v->def.entry_count);
    seq_begin_step(v);
    s_started++;
}

/* FUN_8c0d4b9c: a registered sequence keeps its slot. */
void seq_stop(int handle)
{
    SeqVoice *v = voice_of(handle);
    if (!v) return;
    if (v->handle >= 0) pos_audio_emitter_free(v->handle);
    v->handle = -1;
    v->playing = 0;
    if (!v->held) v->active = 0;
}

int seq_get_volume(int handle, float *a, float *b)
{
    SeqVoice *v = voice_of(handle);
    if (!v) return 0;
    *a = v->vol_a; *b = v->gain;
    return 1;
}

/* (1782) FUN_8c0d6eb4 / FUN_8c0d6f98 on a sequence: a looping one stops at 0
 * and starts above it (rec+0x44 is the test), a single one only gets louder
 * or quieter. */
void seq_set_volume(int handle, int mode, float value)
{
    SeqVoice *v = voice_of(handle);
    if (!v) return;
    if (mode == 1) v->vol_a = value; else v->gain = value;
    float p = v->vol_a * v->gain;
    if (v->handle >= 0 && v->step < v->def.entry_count)
        pos_audio_set_volume(v->handle, 2, p * v->def.entries[v->step].volume);
    if (!v->loop) return;
    if (p == 0.0f) seq_stop(handle); else seq_play(handle);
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
        if (!v->active || !v->playing) continue;
        v->remain -= dt;
        if (v->remain > 0.0f) continue;

        if (v->handle >= 0) { pos_audio_emitter_free(v->handle); v->handle = -1; }
        v->step++;
        if (v->step >= v->def.entry_count) {
            /* (1782) `loop_restart` ist im ganzen Korpus 0; ob es von vorn
             * geht, sagt das Skript (satz+0x44). */
            if (!v->loop) { v->playing = 0; if (!v->held) v->active = 0; continue; }
            v->step = v->def.loop_restart < v->def.entry_count ? v->def.loop_restart : 0;
        }
        seq_begin_step(v);
    }
}

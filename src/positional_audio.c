#include "positional_audio.h"
#include "audio64.h"
#include "ahf_manager.h"
#include <AL/al.h>
#include <AL/alc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

#define MAX_POS_SOURCES 64

static ALCdevice  *s_device  = NULL;
static ALCcontext *s_context = NULL;
static int         s_enabled = 0;

typedef struct {
    ALuint buf;
    ALuint src;
    int    in_use;
} PosSource;

static PosSource s_sources[MAX_POS_SOURCES];
static int       s_source_count = 0;

/* Convert WSND filename hint to AHF ADP path.
   "Environment\COKE_Loop.wav" → finds "...ENVIRONMENT\COKE_LOOP.ADP" in AHF.
   Returns a pointer into the AHF entry table (valid until AHF is unloaded), or NULL. */
static const char *find_adp_for_hint(const char *wsnd_name)
{
    const char *base = wsnd_name;
    for (const char *p = wsnd_name; *p; p++)
        if (*p == '\\' || *p == '/') base = p + 1;

    char stem[256];
    strncpy(stem, base, sizeof(stem) - 5);
    stem[sizeof(stem) - 5] = '\0';
    char *dot = strrchr(stem, '.');
    if (dot) *dot = '\0';
    for (char *p = stem; *p; p++) *p = (char)toupper((unsigned char)*p);
    strcat(stem, ".ADP");

    int n       = game_ahf_entry_count();
    int slen    = (int)strlen(stem);
    for (int i = 0; i < n; i++) {
        const char *path = game_ahf_entry_path(i);
        if (!path) continue;
        int plen = (int)strlen(path);
        if (plen < slen) continue;
        const char *suffix = path + plen - slen;
        int ok = 1;
        for (int j = 0; j < slen; j++)
            if (toupper((unsigned char)suffix[j]) != toupper((unsigned char)stem[j]))
                { ok = 0; break; }
        if (ok) return path;
    }
    return NULL;
}

void pos_audio_init(void)
{
    if (s_device) return;

    s_device = alcOpenDevice(NULL);
    if (!s_device) {
        fprintf(stderr, "[pos_audio] alcOpenDevice failed\n");
        return;
    }
    s_context = alcCreateContext(s_device, NULL);
    if (!s_context) {
        fprintf(stderr, "[pos_audio] alcCreateContext failed\n");
        alcCloseDevice(s_device);
        s_device = NULL;
        return;
    }
    alcMakeContextCurrent(s_context);

    alDistanceModel(AL_INVERSE_DISTANCE_CLAMPED);
    alListener3f(AL_POSITION,   0.0f, 0.0f, 0.0f);
    alListenerf (AL_GAIN,       1.0f);

    s_enabled = 1;
    fprintf(stderr, "[pos_audio] OpenAL: %s / %s\n",
            alGetString(AL_RENDERER), alGetString(AL_VERSION));
}

void pos_audio_shutdown(void)
{
    pos_audio_clear_sources();
    if (s_context) {
        alcMakeContextCurrent(NULL);
        alcDestroyContext(s_context);
        s_context = NULL;
    }
    if (s_device) {
        alcCloseDevice(s_device);
        s_device = NULL;
    }
    s_enabled = 0;
}

int pos_audio_enabled(void) { return s_enabled; }

void pos_audio_update_listener(float x,  float y,  float z,
                               float fx, float fy, float fz,
                               float ux, float uy, float uz)
{
    if (!s_enabled) return;
    alListener3f(AL_POSITION, x, y, z);
    float ori[6] = { fx, fy, fz, ux, uy, uz };
    alListenerfv(AL_ORIENTATION, ori);
}

void pos_audio_add_source(const char *wsnd_name,
                           float x, float y, float z,
                           float ref_dist, float max_dist, float gain,
                           int loop)
{
    if (!s_enabled) return;
    if (s_source_count >= MAX_POS_SOURCES) {
        fprintf(stderr, "[pos_audio] source limit reached\n");
        return;
    }

    const char *adp_path = find_adp_for_hint(wsnd_name);
    if (!adp_path) {
        fprintf(stderr, "[pos_audio] no ADP for '%s'\n", wsnd_name);
        return;
    }

    int n_samples = 0;
    int16_t *pcm = audio64_decode_adp(adp_path, &n_samples);
    if (!pcm || n_samples <= 0) {
        fprintf(stderr, "[pos_audio] decode failed: %s\n", adp_path);
        free(pcm);
        return;
    }

    PosSource *ps = &s_sources[s_source_count];
    alGenBuffers(1, &ps->buf);
    alBufferData(ps->buf, AL_FORMAT_MONO16, pcm, n_samples * 2, 44100);
    free(pcm);

    alGenSources(1, &ps->src);
    alSourcei (ps->src, AL_BUFFER,            (ALint)ps->buf);
    alSource3f(ps->src, AL_POSITION,           x, y, z);
    alSourcef (ps->src, AL_REFERENCE_DISTANCE, ref_dist > 0.0f ? ref_dist : 100.0f);
    alSourcef (ps->src, AL_MAX_DISTANCE,       max_dist > 0.0f ? max_dist : 600.0f);
    alSourcef (ps->src, AL_ROLLOFF_FACTOR,     1.0f);
    alSourcef (ps->src, AL_GAIN,               gain  >  0.0f ? gain : 1.0f);
    alSourcei (ps->src, AL_LOOPING,            loop ? AL_TRUE : AL_FALSE);
    alSourcePlay(ps->src);

    ps->in_use = 1;
    s_source_count++;

    fprintf(stderr, "[pos_audio] source %d: '%s' at (%.0f,%.0f,%.0f) r=%.0f..%.0f\n",
            s_source_count - 1, wsnd_name, x, y, z, ref_dist, max_dist);
}

void pos_audio_clear_sources(void)
{
    if (!s_context) return;
    for (int i = 0; i < s_source_count; i++) {
        if (!s_sources[i].in_use) continue;
        alSourceStop(s_sources[i].src);
        alDeleteSources(1, &s_sources[i].src);
        alDeleteBuffers(1, &s_sources[i].buf);
        s_sources[i].in_use = 0;
    }
    s_source_count = 0;
}

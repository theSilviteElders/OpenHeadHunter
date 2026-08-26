#include "positional_audio.h"
#include "audio64.h"
#include "ahf_manager.h"
#include "object.h"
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
    ALuint src;
    int    in_use;
    int    owner;   /* Objektplatz, an dem der Emitter haengt; -1 = keiner.
                     * Entspricht dem Besitzerzeiger auf +0x18 des
                     * DC-Emittersatzes (FUN_8c0d44c0). */
} PosSource;

static PosSource s_sources[MAX_POS_SOURCES];

/* Decoded-PCM cache, keyed by the resolved AHF entry path.
 *
 * Needed because the script emitters re-register constantly -- API[376]
 * alone has 527 corpus call sites, and an ambient script re-arms its
 * emitters every time the player re-enters a room. Decoding the same ADP
 * per call would stall the frame; buffers are shared and only released
 * together with the sources in pos_audio_clear_sources(). */
#define MAX_POS_BUFFERS 128
typedef struct {
    char   path[256];
    ALuint buf;
} PosBuffer;

static PosBuffer s_buffers[MAX_POS_BUFFERS];
static int       s_buffer_count = 0;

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

/* Decode-once lookup. Returns 0 (an invalid AL name) on failure. */
static ALuint buffer_for(const char *adp_path)
{
    for (int i = 0; i < s_buffer_count; i++)
        if (strcmp(s_buffers[i].path, adp_path) == 0) return s_buffers[i].buf;

    if (s_buffer_count >= MAX_POS_BUFFERS) {
        fprintf(stderr, "[pos_audio] buffer cache full\n");
        return 0;
    }

    int      n_samples = 0;
    int16_t *pcm       = audio64_decode_adp(adp_path, &n_samples);
    if (!pcm || n_samples <= 0) {
        fprintf(stderr, "[pos_audio] decode failed: %s\n", adp_path);
        free(pcm);
        return 0;
    }

    PosBuffer *pb = &s_buffers[s_buffer_count];
    alGenBuffers(1, &pb->buf);
    alBufferData(pb->buf, AL_FORMAT_MONO16, pcm, n_samples * 2, 44100);
    free(pcm);
    snprintf(pb->path, sizeof(pb->path), "%s", adp_path);
    s_buffer_count++;
    return pb->buf;
}

/* Claim a pool slot. Non-looping sources that have finished playing are
 * reclaimed first -- one-shot emitters (the common case) are never freed
 * explicitly by the scripts, so without this the pool would fill up. */
static int claim_slot(void)
{
    for (int i = 0; i < MAX_POS_SOURCES; i++)
        if (!s_sources[i].in_use) return i;

    for (int i = 0; i < MAX_POS_SOURCES; i++) {
        ALint state = 0, looping = 0;
        alGetSourcei(s_sources[i].src, AL_SOURCE_STATE, &state);
        alGetSourcei(s_sources[i].src, AL_LOOPING,      &looping);
        if (state != AL_PLAYING && !looping) {
            alDeleteSources(1, &s_sources[i].src);
            s_sources[i].in_use = 0;
            return i;
        }
    }
    return -1;
}

static int start_source(const char *wsnd_name,
                        float x, float y, float z,
                        float ref_dist, float max_dist, float gain,
                        int loop, int world_space, int verbose)
{
    if (!s_enabled) return -1;

    const char *adp_path = find_adp_for_hint(wsnd_name);
    if (!adp_path) {
        if (verbose) fprintf(stderr, "[pos_audio] no ADP for '%s'\n", wsnd_name);
        return -1;
    }
    ALuint buf = buffer_for(adp_path);
    if (!buf) return -1;

    int slot = claim_slot();
    if (slot < 0) {
        if (verbose) fprintf(stderr, "[pos_audio] source limit reached\n");
        return -1;
    }

    PosSource *ps = &s_sources[slot];
    alGenSources(1, &ps->src);
    alSourcei (ps->src, AL_BUFFER,   (ALint)buf);
    alSourcef (ps->src, AL_GAIN,     gain > 0.0f ? gain : 1.0f);
    alSourcei (ps->src, AL_LOOPING,  loop ? AL_TRUE : AL_FALSE);

    if (world_space) {
        alSourcei (ps->src, AL_SOURCE_RELATIVE,    AL_FALSE);
        alSource3f(ps->src, AL_POSITION,           x, y, z);
        alSourcef (ps->src, AL_REFERENCE_DISTANCE, ref_dist > 0.0f ? ref_dist : 100.0f);
        alSourcef (ps->src, AL_MAX_DISTANCE,       max_dist > 0.0f ? max_dist : 600.0f);
        alSourcef (ps->src, AL_ROLLOFF_FACTOR,     1.0f);
    } else {
        /* DC emitter types 9/10: no attenuation, no panning. */
        alSourcei (ps->src, AL_SOURCE_RELATIVE, AL_TRUE);
        alSource3f(ps->src, AL_POSITION,        0.0f, 0.0f, 0.0f);
        alSourcef (ps->src, AL_ROLLOFF_FACTOR,  0.0f);
    }
    alSourcePlay(ps->src);
    ps->in_use = 1;
    ps->owner  = -1;

    if (verbose)
        fprintf(stderr, "[pos_audio] source %d: '%s' at (%.0f,%.0f,%.0f) r=%.0f..%.0f\n",
                slot, wsnd_name, x, y, z, ref_dist, max_dist);
    return slot;
}

void pos_audio_add_source(const char *wsnd_name,
                           float x, float y, float z,
                           float ref_dist, float max_dist, float gain,
                           int loop)
{
    start_source(wsnd_name, x, y, z, ref_dist, max_dist, gain, loop, 1, 1);
}

int pos_audio_emitter_start(const char *wsnd_name,
                            float x, float y, float z,
                            float ref_dist, float max_dist, float gain,
                            int loop, int world_space)
{
    /* Mostly quiet: the script emitters fire far too often for per-call
     * logging, and a missing ADP is routine (this port only has one AHF
     * open at a time, so cross-archive sounds simply are not there). The
     * first few are logged so it stays visible whether the ASB emitter
     * chain is reaching OpenAL at all. */
    static int logged = 0;
    int verbose = (logged < 8);
    int h = start_source(wsnd_name, x, y, z, ref_dist, max_dist, gain,
                         loop, world_space, verbose);
    if (verbose) logged++;
    return h;
}

void pos_audio_emitter_stop(int handle)
{
    if (!s_enabled || handle < 0 || handle >= MAX_POS_SOURCES) return;
    if (!s_sources[handle].in_use) return;
    alSourceStop(s_sources[handle].src);
}

void pos_audio_emitter_free(int handle)
{
    if (!s_enabled || handle < 0 || handle >= MAX_POS_SOURCES) return;
    if (!s_sources[handle].in_use) return;
    alSourceStop(s_sources[handle].src);
    alDeleteSources(1, &s_sources[handle].src);
    s_sources[handle].in_use = 0;
    s_sources[handle].owner  = -1;
}

void pos_audio_emitter_set_position(int handle, float x, float y, float z)
{
    if (!s_enabled || handle < 0 || handle >= MAX_POS_SOURCES) return;
    if (!s_sources[handle].in_use) return;
    alSource3f(s_sources[handle].src, AL_POSITION, x, y, z);
}

void pos_audio_emitter_attach(int handle, int obj_handle)
{
    if (!s_enabled || handle < 0 || handle >= MAX_POS_SOURCES) return;
    if (!s_sources[handle].in_use) return;
    s_sources[handle].owner = obj_handle;
    /* Sofort einmal nachziehen, damit ein Emitter nicht ein Bild lang an
     * der Stelle steht, an der er angemeldet wurde. */
    if (obj_handle >= 0) pos_audio_tick();
}

int pos_audio_attached_count(void)
{
    int n = 0;
    for (int i = 0; i < MAX_POS_SOURCES; i++)
        if (s_sources[i].in_use && s_sources[i].owner >= 0) n++;
    return n;
}

/* Der Besitzer-Nachzug aus FUN_8c0d2a70. Die DC liest die Ortsspalte einer
 * 3x4-Matrix (`FUN_8c09aeb2`: +0xc/+0x1c/+0x2c ab `besitzer+8`); im Port ist
 * das `world_matrix[3]/[7]/[11]` -- aber nur, wenn das Objekt die Matrix
 * ueberhaupt fuehrt. Objekte aus `objman_create_from_aob` tragen stattdessen
 * `pos`, und ein bedingungsloser Zugriff auf `world_matrix` haette jeden
 * solchen Emitter auf (0,0,0) gezogen -- derselbe Fehler, der im
 * Bodenschatten schon einmal drinstand (siehe object_type.c). */
void pos_audio_tick(void)
{
    if (!s_enabled) return;
    ObjectManager *mgr = objman_get_global();
    if (!mgr) return;

    for (int i = 0; i < MAX_POS_SOURCES; i++) {
        PosSource *ps = &s_sources[i];
        if (!ps->in_use || ps->owner < 0) continue;

        GameObject *o = objman_get(mgr, ps->owner);
        if (!o) { ps->owner = -1; continue; }

        float x, y, z;
        if (o->flags & OBJ_FLAG_USE_WORLD_MATRIX) {
            x = o->world_matrix[3]; y = o->world_matrix[7]; z = o->world_matrix[11];
        } else {
            x = o->pos[0]; y = o->pos[1]; z = o->pos[2];
        }
        alSource3f(ps->src, AL_POSITION, x, y, z);
    }
}

void pos_audio_attached_dump(const char *tag)
{
    ObjectManager *mgr = objman_get_global();
    for (int i = 0; i < MAX_POS_SOURCES; i++) {
        PosSource *ps = &s_sources[i];
        if (!ps->in_use || ps->owner < 0) continue;
        ALfloat p[3] = { 0.0f, 0.0f, 0.0f };
        if (s_enabled) alGetSource3f(ps->src, AL_POSITION, &p[0], &p[1], &p[2]);
        GameObject *o = mgr ? objman_get(mgr, ps->owner) : NULL;
        fprintf(stderr, "%s Emitter %d <- Objekt %d%s: (%.1f, %.1f, %.1f)\n",
                tag ? tag : "[anheftung]", i, ps->owner,
                o ? "" : " (leer!)", p[0], p[1], p[2]);
    }
}

int pos_audio_attach_selftest(const char *tag)
{
    if (!s_enabled) return 0;
    ObjectManager *mgr = objman_get_global();
    if (!mgr) return 0;

    for (int i = 0; i < MAX_POS_SOURCES; i++) {
        PosSource *ps = &s_sources[i];
        if (!ps->in_use || ps->owner < 0) continue;
        GameObject *o = objman_get(mgr, ps->owner);
        if (!o) continue;

        ALfloat before[3] = { 0, 0, 0 }, after[3] = { 0, 0, 0 };
        alGetSource3f(ps->src, AL_POSITION, &before[0], &before[1], &before[2]);

        const float dx = 1000.0f, dy = 250.0f, dz = -500.0f;
        int wm = (o->flags & OBJ_FLAG_USE_WORLD_MATRIX) != 0;
        float save[3];
        if (wm) { save[0]=o->world_matrix[3]; save[1]=o->world_matrix[7]; save[2]=o->world_matrix[11];
                  o->world_matrix[3]+=dx; o->world_matrix[7]+=dy; o->world_matrix[11]+=dz; }
        else    { save[0]=o->pos[0]; save[1]=o->pos[1]; save[2]=o->pos[2];
                  o->pos[0]+=dx; o->pos[1]+=dy; o->pos[2]+=dz; }

        pos_audio_tick();
        alGetSource3f(ps->src, AL_POSITION, &after[0], &after[1], &after[2]);

        if (wm) { o->world_matrix[3]=save[0]; o->world_matrix[7]=save[1]; o->world_matrix[11]=save[2]; }
        else    { o->pos[0]=save[0]; o->pos[1]=save[1]; o->pos[2]=save[2]; }
        pos_audio_tick();

        fprintf(stderr,
                "%s Nachfuehrung: Emitter %d an Objekt %d, Versatz (%.0f,%.0f,%.0f)\n"
                "%s   vorher (%.1f, %.1f, %.1f) -> nachher (%.1f, %.1f, %.1f)  = %s\n",
                tag, i, ps->owner, dx, dy, dz, tag,
                before[0], before[1], before[2], after[0], after[1], after[2],
                (after[0]-before[0] == dx && after[1]-before[1] == dy &&
                 after[2]-before[2] == dz) ? "gefolgt" : "NICHT gefolgt");
        return 1;
    }
    fprintf(stderr, "%s Nachfuehrung: nichts angeheftet, nicht getestet\n", tag);
    return 0;
}

void pos_audio_clear_sources(void)
{
    if (!s_context) return;
    for (int i = 0; i < MAX_POS_SOURCES; i++) {
        if (!s_sources[i].in_use) continue;
        alSourceStop(s_sources[i].src);
        alDeleteSources(1, &s_sources[i].src);
        s_sources[i].in_use = 0;
        s_sources[i].owner  = -1;
    }
    for (int i = 0; i < s_buffer_count; i++)
        alDeleteBuffers(1, &s_buffers[i].buf);
    s_buffer_count = 0;
}

#include "aica_reverb.h"
#include "reverb_send.h"
#include <AL/alext.h>
#include "config.h"
#include "positional_audio.h"
#include "audio64.h"
#include "ahf_manager.h"
#include "object.h"
#include "asb_vm.h"
/* Bewusst lokal deklariert statt in asb_vm.h -- die Datei traegt fremde,
 * nicht zu committende Arbeit. Definition in asb_api.c. */
extern int asb_collision_query_segment_rom(const float a[3], const float b[3], int mode, unsigned mask, ActHit *out);
extern int asb_collision_query_segment_masked(const float a[3], const float b[3],
                                              unsigned query_mask, ActHit *out);
#include <math.h>
#include <AL/al.h>
#include <AL/alc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include "seq_loader.h"

/* (1782) 192 instead of 64: the scripts register up to about a hundred sounds
 * per level and those keep their slots (OpenAL Soft allows 256 sources). */
#define MAX_POS_SOURCES 192

static ALCdevice  *s_device  = NULL;
static ALCcontext *s_context = NULL;
static int         s_enabled = 0;

typedef struct {
    ALuint src;
    int    in_use;
    int    owner;   /* Objektplatz, an dem der Emitter haengt; -1 = keiner.
                     * Entspricht dem Besitzerzeiger auf +0x18 des
                     * DC-Emittersatzes (FUN_8c0d44c0). */
    int    world;   /* raeumlich (satz+0x3e in {1,2,5,6}) oder nicht (9/10) */
    float  pos[3];      /* satz+0x00..0x08 */
    /* ZWEI Lautstaerkefaktoren, wie auf der DC. `FUN_8c0d707c` bekommt ihr
     * PRODUKT als Verstaerkung; `API[379]` kann jeden einzeln setzen oder
     * ueberblenden (Modus 1 = vol_a, Modus 2 = vol_b). Die Anmeldung
     * schreibt den Skriptwert nach vol_b und laesst vol_a auf 1.0. */
    float  vol_a;       /* satz+0x24 -- Laufzeitfaktor, Startwert 1.0     */
    float  vol_b;       /* satz+0x28 -- der Wert AUS dem Skript           */
    float  max_dist;    /* satz+0x20 -- Abschaltentfernung UND Bezugsmass */
    float  ref_dist;    /* satz+0x1c -- innerhalb davon volle Lautstaerke */
    int    film_paused; /* (2029) held under a film */
    int    menu_paused; /* (1348) vom Klangmodus angehalten */
    int    layer;       /* (1351) Ebene (DC rec+0x4a): der Modus beim Start */
    /* (1580) Wiedergabestand in BILDZEIT, nur unter HH_FIXED_DT gelesen. */
    unsigned start_frame; float dur_s; int loop; int stopped;
    int held;           /* (1782) registered by a script: the slot is never reclaimed */
    char name[48];      /* for HH_EMITTER_TRACE */
} PosSource;

/* (1580) Unter HH_FIXED_DT ist jede andere Uhr Bildzeit; der von OpenAL
 * gemeldete Wiedergabestand laeuft aber in Echtzeit auf dem Geraetefaden.
 * rat_pool.c fragt ihn VOR dc_rand() ab (`!playing && dc_rand(..)`), also
 * entschied die Maschinenlast, ob die Zufallsfolge einen Schritt weiterlief
 * -- danach liefen Ratten und alle spaeter wuerfelnden Gegner auseinander
 * (S27_HQ_3, todo (1579)). Hier: Startbild + Pufferlaenge statt OpenAL.
 * HH_AUDIO_STATE_OLD=1 = alt. */
#ifndef ALC_STEREO_BASIC_SOFT
#define ALC_STEREO_BASIC_SOFT 0x19AE   /* (1991) plain amplitude pan, as the AICA */
#endif
extern unsigned int kmyGetFrameCount(void);
static int det_fps(void)
{
    static int f = -1;
    if (f < 0) {
        const char *e = getenv("HH_FIXED_DT"), *o = getenv("HH_AUDIO_STATE_OLD");
        f = (e && atoi(e) > 0 && !(o && o[0] == '1')) ? atoi(e) : 0;
    }
    return f;
}

/* Hoererposition, wie sie zuletzt gesetzt wurde. Auf der DC steht sie in
 * `DAT_8c2c1684` und wird von `FUN_8c0d2a70` fuer beides gebraucht:
 * Entfernung und Sichtlinie. */
static float s_listener[3], s_listen_fwd[3] = { 0.0f, 0.0f, 1.0f };

/* DAT_8c151d90 -- siehe positional_audio.h. */
static unsigned s_group_mask;

/* Was der letzte `pos_audio_tick()` an Daempfung getan hat -- fuer den
 * Selbsttest, damit die Wirkung an Zahlen haengt. */
static int   s_curve_verbose;
static int   s_tick_world, s_tick_far, s_tick_occluded, s_tick_damped;
static float s_tick_min_factor = 1.0f;

static PosSource s_sources[MAX_POS_SOURCES];
static void source_reverb(const PosSource *ps, float makeup);   /* (1990) */
static void source_place(PosSource *ps, float g);              /* (1991) */
static int  pan_old(void);
static int  reverb_old(void);
static int s_snd_mode;   /* (1351) 0x8c2ce854, see pos_audio_set_mode() */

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

/* (1163) Mono for OpenAL: ALC_SOFT_output_mode asks the device to render to
 * one channel (OpenAL Soft >= 1.20).  Without the extension it stays stereo
 * and says so once. */
void pos_audio_set_mono(int mono)
{
    acSystemSetStereoOrMono(mono);
    if (!s_device) return;
    if (!alcIsExtensionPresent(s_device, "ALC_SOFT_output_mode") ||
        !alcIsExtensionPresent(s_device, "ALC_SOFT_HRTF")) {
        static int said = 0;
        if (!said++) fprintf(stderr, "[pos_audio] kein ALC_SOFT_output_mode -- 3D-Ton bleibt stereo\n");
        return;
    }
    LPALCRESETDEVICESOFT reset = (LPALCRESETDEVICESOFT)alcGetProcAddress(s_device, "alcResetDeviceSOFT");
    if (!reset) return;
    ALCint attr[] = { ALC_OUTPUT_MODE_SOFT, mono ? ALC_MONO_SOFT : ALC_STEREO_BASIC_SOFT, 0 };
    ALCboolean ok = reset(s_device, attr);
    if (getenv("HH_AUDIO_TRACE")) {
        ALCint mode = 0;
        alcGetIntegerv(s_device, ALC_OUTPUT_MODE_SOFT, 1, &mode);
        fprintf(stderr, "[pos_audio] Ausgabe %s (Reset %d, Modus 0x%x)\n", mono ? "mono" : "stereo", ok, mode);
    }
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
    /* (1163) the stored AUDIO option, as the DC applies it at boot */
    pos_audio_set_mono(!g_config.opt_audio);

    /* LINEAR, nicht die Voreinstellung. `FUN_8c0d707c` rechnet
     * `gain * (max - d) / (max - ref)`, innen und aussen geklemmt -- das ist
     * Wort fuer Wort AL_LINEAR_DISTANCE_CLAMPED mit Rolloff 1. Die
     * Voreinstellung AL_INVERSE_DISTANCE_CLAMPED ist eine Hyperbel: sie
     * erreicht die Null nie und laesst jenseits von `max_dist` einen
     * hoerbaren Bodensatz stehen (gemessen: 0.022 bis 0.100 bei Emittern,
     * die zwei- bis elffach ausserhalb ihrer eigenen Reichweite stehen), und
     * innerhalb der Reichweite weicht sie deutlich ab (d=1911, ref=1000,
     * max=4000: DC 0.453 gegen 0.340).
     *
     * `HH_DISTMODEL=inverse` stellt die alte Voreinstellung wieder her --
     * der Kontrollarm. */
    {
        const char *dm = getenv("HH_DISTMODEL");
        alDistanceModel((dm && strcmp(dm, "inverse") == 0)
                        ? AL_INVERSE_DISTANCE_CLAMPED
                        : AL_LINEAR_DISTANCE_CLAMPED);
    }
    alListener3f(AL_POSITION,   0.0f, 0.0f, 0.0f);
    alListenerf (AL_GAIN,       1.0f);

    s_group_mask = 0;      /* FUN_8c0d2814 loescht die Maske beim Start */
    s_enabled = 1;
    if (!reverb_old()) {   /* (1990) FUN_8c02e2a4("Reverb\\HHrev") */
        int n; float *ir = aica_reverb_load(&n);
        if (ir) reverb_init(ir, n);
        else fprintf(stderr, "[reverb] REVERB/HHREV.FPB/.FOB nicht gefunden -- kein Hall\n");
        free(ir);
    } else pos_audio_set_sfx_level(1.0f, 0);
    fprintf(stderr, "[pos_audio] OpenAL: %s / %s\n",
            alGetString(AL_RENDERER), alGetString(AL_VERSION));
}

void pos_audio_shutdown(void)
{
    pos_audio_clear_sources();
    if (s_context) reverb_shutdown();                             /* (1990) */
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

/* FUN_8c0d73e4. Die DC schiebt mit `bit & 0x1f`, negative Werte laufen dort
 * in einen Rechtsschiebe-Zweig, der immer 0 liefert -- hier schlicht
 * verworfen, weil kein Aufrufer des Korpus einen negativen Wert uebergibt. */
void pos_audio_group_set(int bit, int on)
{
    if (bit < 0 || bit > 31) return;
    unsigned m = 1u << bit;
    if (on) s_group_mask |= m; else s_group_mask &= ~m;
}

/* FUN_8c0d741c. */
int pos_audio_group_enabled(int bit)
{
    if (bit < 0 || bit > 31) return 0;
    return (s_group_mask & (1u << bit)) != 0;
}

unsigned pos_audio_group_mask(void) { return s_group_mask; }

void pos_audio_update_listener(float x,  float y,  float z,
                               float fx, float fy, float fz,
                               float ux, float uy, float uz)
{
    if (!s_enabled) return;
    s_listener[0] = x; s_listener[1] = y; s_listener[2] = z;
    s_listen_fwd[0] = fx; s_listen_fwd[1] = fy; s_listen_fwd[2] = fz;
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

    int      n_samples = 0, rate = 44100;
    int16_t *pcm       = audio64_decode_adp(adp_path, &n_samples, &rate);
    if (!pcm || n_samples <= 0) {
        fprintf(stderr, "[pos_audio] decode failed: %s\n", adp_path);
        free(pcm);
        return 0;
    }

    /* (2010) The rate is the file's own (FUN_8c02c628 -> 0x8c1faae4): 117
     * archive sounds are 22050 Hz -- every spoken comment among them -- and 42
     * are 11025; at a fixed 44100 they ran two and four times too fast and
     * one and two octaves too high.  HH_ADP_RATE_OLD=1 = alt. */
    { const char *old = getenv("HH_ADP_RATE_OLD"); if (old && old[0] == '1') rate = 44100; }
    if (getenv("HH_ADP_TRACE")) fprintf(stderr, "[adp] '%s' %d Hz, %.2f s\n", adp_path, rate, (double)n_samples / rate);
    PosBuffer *pb = &s_buffers[s_buffer_count];
    alGenBuffers(1, &pb->buf);
    alBufferData(pb->buf, AL_FORMAT_MONO16, pcm, n_samples * 2, rate);
    free(pcm);
    snprintf(pb->path, sizeof(pb->path), "%s", adp_path);
    s_buffer_count++;
    return pb->buf;
}

/* (449) Siehe positional_audio.h. Ein eigener, listenerfester Quellplatz --
 * bewusst NICHT aus dem Weltquellen-Pool, damit ein Cutscene-Ruf keinen
 * Umgebungston verdraengt. */
static ALuint s_stream_src = 0;

static float s_2d_gain = 1.0f;     /* (1117) 0x8c1f5274[3] */
static int   s_2d_paused;

/* (1991) mono: both sides full; stereo: each channel on its own side */
static void stream_gain(void)
{
    if (!s_stream_src) return;
    ALint b = 0, ch = 1;
    alGetSourcei(s_stream_src, AL_BUFFER, &b);
    if (b) alGetBufferi((ALuint)b, AL_CHANNELS, &ch);
    alSourcef(s_stream_src, AL_MAX_GAIN, 2.0f);
    alSourcei(s_stream_src, AL_DIRECT_CHANNELS_SOFT, ch == 2 && !pan_old());
    alSourcef(s_stream_src, AL_GAIN, s_2d_gain * (ch == 2 || pan_old() ? 1.0f : 1.6788f));
}

void pos_audio_2d_set_gain(float gain)
{
    if (gain < 0.0f) gain = 0.0f;
    if (gain > 1.0f) gain = 1.0f;
    s_2d_gain = gain;
    stream_gain();
}
float pos_audio_2d_gain(void) { return s_2d_gain; }

void pos_audio_2d_pause(int on)
{
    if (!s_stream_src) { s_2d_paused = 0; return; }
    ALint st = 0;
    alGetSourcei(s_stream_src, AL_SOURCE_STATE, &st);
    if (on && st == AL_PLAYING) { alSourcePause(s_stream_src); s_2d_paused = 1; }
    else if (!on && s_2d_paused) { if (st == AL_PAUSED) alSourcePlay(s_stream_src); s_2d_paused = 0; }
}

int pos_audio_play_2d(const char *adp_path)
{
    if (!adp_path || !*adp_path) return -1;
    /* Eigene Pufferbildung statt `buffer_for()`: die Datei kommt aus dem
     * Dateisystem, nicht aus dem Archiv, und ihre Abtastrate steht im Kopf
     * (44100 unter `STREAMS/` gegen 22050 im Archiv). */
    static ALuint s_stream_buf = 0;
    static char   s_stream_path[512];
    if (s_stream_buf == 0 || strcmp(s_stream_path, adp_path) != 0) {
        int n = 0, rate = 22050, ch = 1;
        int16_t *pcm = audio64_decode_adp_file(adp_path, &n, &rate, &ch);
        if (!pcm || n <= 0) {
            fprintf(stderr, "[pos_audio] 2D-Strom: '%s' nicht dekodierbar\n", adp_path);
            free(pcm);
            return -1;
        }
        if (s_stream_buf) alDeleteBuffers(1, &s_stream_buf);
        alGenBuffers(1, &s_stream_buf);
        /* (464) Zweikanalige Stroeme werden jetzt richtig entschraenkt --
         * `adpcm_decode_stereo()`, Koernung gemessen. `n` zaehlt Einzelwerte,
         * die Dauer also n/(Kanaele*Rate). */
        alBufferData(s_stream_buf, (ch == 2) ? AL_FORMAT_STEREO16 : AL_FORMAT_MONO16,
                     pcm, n * 2, rate);
        free(pcm);
        snprintf(s_stream_path, sizeof(s_stream_path), "%s", adp_path);
        fprintf(stderr, "[pos_audio] 2D-Strom geladen: %s -- %d Abtastwerte @ %d Hz, "
                        "%d Kanal/Kanaele = %.1f s\n", adp_path, n, rate, ch,
                (double)n / (double)(rate * (ch > 0 ? ch : 1)));
    }
    ALuint buf = s_stream_buf;
    if (!buf) return -1;
    if (!s_stream_src) {
        alGenSources(1, &s_stream_src);
        if (!s_stream_src) return -1;
    }
    alSourceStop(s_stream_src);
    alSourcei(s_stream_src, AL_BUFFER, (ALint)buf);
    alSourcei(s_stream_src, AL_SOURCE_RELATIVE, AL_TRUE);
    alSource3f(s_stream_src, AL_POSITION, 0.0f, 0.0f, 0.0f);
    alSourcei(s_stream_src, AL_LOOPING, AL_FALSE);
    stream_gain();                                 /* (1117) der gespeicherte Pegel */
    s_2d_paused = 0;
    alSourcePlay(s_stream_src);
    return 0;
}

void pos_audio_stop_2d(int handle)
{
    (void)handle;
    if (s_stream_src) alSourceStop(s_stream_src);
}

/* Claim a pool slot. Non-looping sources that have finished playing are
 * reclaimed first -- one-shot emitters (the common case) are never freed
 * explicitly by the scripts, so without this the pool would fill up. */
static int claim_slot(void)
{
    for (int i = 0; i < MAX_POS_SOURCES; i++)
        if (!s_sources[i].in_use) return i;

    for (int i = 0; i < MAX_POS_SOURCES; i++) {
        if (s_sources[i].held) continue;
        ALint state = 0, looping = 0;
        alGetSourcei(s_sources[i].src, AL_SOURCE_STATE, &state);
        alGetSourcei(s_sources[i].src, AL_LOOPING,      &looping);
        if (det_fps() > 0) {   /* (1580) Platzvergabe ebenfalls nach Bildzeit */
            const PosSource *ps = &s_sources[i];
            state = (!ps->stopped && !ps->menu_paused && (ps->loop ||
                     (float)(kmyGetFrameCount() - ps->start_frame) < ps->dur_s * (float)det_fps())) ? AL_PLAYING : AL_STOPPED;
        }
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
                        int loop, int world_space, int verbose, int silent)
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
    {   ALint sz = 0, fq = 0, ch = 0, bits = 0;
        alGetBufferi(buf, AL_SIZE, &sz); alGetBufferi(buf, AL_FREQUENCY, &fq);
        alGetBufferi(buf, AL_CHANNELS, &ch); alGetBufferi(buf, AL_BITS, &bits);
        ps->dur_s = (fq > 0 && ch > 0 && bits > 0) ? (float)sz / (float)(fq * ch * (bits / 8)) : 0.0f;
        ps->start_frame = kmyGetFrameCount(); ps->loop = loop ? 1 : 0; ps->stopped = silent; }
    ps->held      = silent;
    snprintf(ps->name, sizeof ps->name, "%s", wsnd_name);
    ps->in_use    = 1;
    ps->menu_paused = 0; ps->film_paused = 0;
    ps->layer     = s_snd_mode;   /* (1351) started under mode m -> not held by m */
    ps->owner     = -1;
    ps->world     = world_space;
    ps->pos[0]    = x; ps->pos[1] = y; ps->pos[2] = z;
    ps->vol_a     = 1.0f;
    ps->vol_b     = gain > 0.0f ? gain : 1.0f;
    ps->max_dist  = max_dist > 0.0f ? max_dist : 600.0f;
    ps->ref_dist  = ref_dist > 0.0f ? ref_dist : 100.0f;
    source_place(ps, ps->vol_b);                                  /* (1991) */
    if (!silent) alSourcePlay(ps->src);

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
    start_source(wsnd_name, x, y, z, ref_dist, max_dist, gain, loop, 1, 1, 0);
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
    static int logged = 0, all = -1;
    if (all < 0) { const char *e = getenv("HH_EMITTER_TRACE"); all = (e && e[0] == '1'); }
    int verbose = all || (logged < 8);
    int h = start_source(wsnd_name, x, y, z, ref_dist, max_dist, gain,
                         loop, world_space, verbose, 0);
    if (verbose) logged++;
    return h;
}

static int emitter_trace(void)
{
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_EMITTER_TRACE"); on = (e && e[0] == '1'); }
    return on;
}

/* (1782) API[368]/[371] -> FUN_8c0d4294 / FUN_8c0d44c0: registering only fills
 * the record -- rec+0x41 (playing) and rec+0x42 (pending) are both written 0,
 * so nothing is heard until API[369] or a fade of API[379] starts it. The
 * gain is clamped at 0 from below only, the radii are taken as they are. */
int pos_audio_emitter_create(const char *name, float x, float y, float z,
                             float ref_dist, float max_dist, float gain,
                             int loop, int world_space, int layer)
{
    int h = start_source(name, x, y, z, ref_dist, max_dist, gain, loop, world_space, 0, 1);
    if (h < 0) {
        if (emitter_trace()) fprintf(stderr, "[emitter] angelegt FEHLT '%s'\n", name);
        return -1;
    }
    PosSource *ps = &s_sources[h];
    ps->layer    = layer;
    ps->vol_b    = gain > 0.0f ? gain : 0.0f;
    ps->ref_dist = ref_dist;
    ps->max_dist = max_dist;
    if (world_space && max_dist > ref_dist) {
        alSourcef(ps->src, AL_REFERENCE_DISTANCE, ref_dist);
        alSourcef(ps->src, AL_MAX_DISTANCE,       max_dist);
    }
    if (emitter_trace()) fprintf(stderr, "[emitter] angelegt %d '%s' Schleife=%d Ebene=%d Laut=%.2f r=%.0f..%.0f\n",
                                 h, name, loop, layer, ps->vol_b, ref_dist, max_dist);
    return h;
}

static void owner_follow(PosSource *ps);

/* (1782) FUN_8c0d4a32 = API[369]: start a registered emitter from the
 * beginning, at its owner's place; nothing happens while it plays, so a script
 * may call it on every tick. Below the sound mode's layer a loop waits and a
 * one-shot is dropped (FUN_8c0d2a70, 0x8c0d2aae..0x8c0d2b0c). */
void pos_audio_emitter_play(int handle)
{
    if (!s_enabled || handle < 0 || handle >= MAX_POS_SOURCES) return;
    PosSource *ps = &s_sources[handle];
    if (!ps->in_use || pos_audio_emitter_playing(handle)) return;
    owner_follow(ps);
    float g = ps->vol_a * ps->vol_b;
    if (ps->world) {
        float dx = ps->pos[0] - s_listener[0], dy = ps->pos[1] - s_listener[1], dz = ps->pos[2] - s_listener[2];
        if (!(sqrtf(dx*dx + dy*dy + dz*dz) < ps->max_dist)) {
            if (!ps->loop) return;      /* 0x8c0d2cc4: an unheard one-shot never starts */
            g = 0.0f;
        }
    }
    if (ps->layer < s_snd_mode && !ps->loop) return;
    source_place(ps, g);
    alSourceRewind(ps->src);
    alSourcePlay(ps->src);
    ps->stopped = 0;
    ps->menu_paused = 0; ps->film_paused = 0;
    ps->start_frame = kmyGetFrameCount();
    if (ps->layer < s_snd_mode) { alSourcePause(ps->src); ps->menu_paused = 1; }
    if (emitter_trace()) fprintf(stderr, "[emitter] Bild %u START %d '%s' Laut=%.2f\n", kmyGetFrameCount(), handle, ps->name, g);
}

void pos_audio_emitter_set_layer(int handle, int layer)
{
    if (!s_enabled || handle < 0 || handle >= MAX_POS_SOURCES || !s_sources[handle].in_use) return;
    s_sources[handle].layer = layer;
    source_place(&s_sources[handle], s_sources[handle].vol_a * s_sources[handle].vol_b);
}

void pos_audio_emitter_stop(int handle)
{
    if (!s_enabled || handle < 0 || handle >= MAX_POS_SOURCES) return;
    if (!s_sources[handle].in_use) return;
    if (emitter_trace() && s_sources[handle].held && pos_audio_emitter_playing(handle))
        fprintf(stderr, "[emitter] Bild %u STOPP %d '%s'\n", kmyGetFrameCount(), handle, s_sources[handle].name);
    alSourceStop(s_sources[handle].src);
    s_sources[handle].stopped = 1;
    s_sources[handle].menu_paused = 0;
    s_sources[handle].film_paused = 0;
}

int pos_audio_emitter_playing(int handle)
{
    if (!s_enabled || handle < 0 || handle >= MAX_POS_SOURCES) return 0;
    if (!s_sources[handle].in_use) return 0;
    if (det_fps() > 0) {
        const PosSource *ps = &s_sources[handle];
        if (ps->stopped) return 0;
        if (ps->loop) return 1;
        return (float)(kmyGetFrameCount() - ps->start_frame) < ps->dur_s * (float)det_fps();
    }
    if (s_sources[handle].menu_paused) return 1;   /* (1782) FUN_8c0d4bdc: playing OR pending */
    ALint st = 0;
    alGetSourcei(s_sources[handle].src, AL_SOURCE_STATE, &st);
    return st == AL_PLAYING;
}

/* (1348)/(1351) FUN_8c0d7918(mode) and its reader, the spatialiser
 * FUN_8c0d2a70 (0x8c0d2aae..): every emitter whose layer rec+0x4a is below
 * the mode 0x8c2ce854 is held (rec+0x41 playing = 0, rec+0x42 paused = 1)
 * and goes on once the mode drops to or below its layer.  Setters: 4 = the
 * pause menu, a cutscene with a sound track, the radio message, the
 * licence result, Game Over; 5 = the idle dimmer FUN_8c0ce2f8; 0 = back.
 * The DC's layer comes from the sound list (+6); this port takes the mode
 * a source was started under -- the menu's own sounds start under 4 and so
 * play in the menu but hold under the dimmer's 5, like the ROM's. */
int  pos_audio_get_mode(void) { return s_snd_mode; }
/* HH_SND_MODE_OLD=1: cutscene, radio, licence result and Game Over leave the
 * sound mode alone (1349)/(1350). */
int  pos_audio_snd_mode_old(void) { const char *e = getenv("HH_SND_MODE_OLD"); return e && e[0] == '1'; }
void pos_audio_set_mode(int mode)
{
    s_snd_mode = mode;
    if (!s_enabled) return;
    int held = 0, freed = 0;
    for (int i = 0; i < MAX_POS_SOURCES; i++) {
        PosSource *ps = &s_sources[i];
        if (!ps->in_use) continue;
        ALint st = 0;
        alGetSourcei(ps->src, AL_SOURCE_STATE, &st);
        if (ps->layer < mode) {
            if (st == AL_PLAYING && ps->held && !ps->loop) { alSourceStop(ps->src); ps->stopped = 1; }   /* (1782) 0x8c0d2b02: a one-shot is dropped */
            else if (st == AL_PLAYING) { alSourcePause(ps->src); ps->menu_paused = 1; held++; }
        } else if (ps->menu_paused) {
            if (st == AL_PAUSED) alSourcePlay(ps->src);
            ps->menu_paused = 0; freed++;
        }
    }
    fprintf(stderr, "[pos_audio] Klangmodus %d: %d angehalten, %d fortgesetzt\n", mode, held, freed);
}
/* (2029) FUN_8c02e084, before a film: acDigiStop on all 16 effect voices.  A
 * loop is only a request to the emitter tick and sounds again afterwards, a
 * one-shot is gone. */
void pos_audio_film(int on)
{
    int loops = 0, shots = 0;
    if (!s_enabled) return;
    for (int i = 0; i < MAX_POS_SOURCES; i++) {
        PosSource *ps = &s_sources[i];
        if (!ps->in_use) continue;
        ALint st = 0;
        alGetSourcei(ps->src, AL_SOURCE_STATE, &st);
        if (on && st == AL_PLAYING) {
            if (ps->loop) { alSourcePause(ps->src); ps->film_paused = 1; loops++; }
            else { alSourceStop(ps->src); ps->stopped = 1; shots++; }
        } else if (!on && ps->film_paused) {
            ps->film_paused = 0;
            if (st == AL_PAUSED && !ps->menu_paused) { alSourcePlay(ps->src); loops++; }
        }
    }
    fprintf(stderr, "[pos_audio] Film %s: %d Schleifen, %d Einzelklaenge\n", on ? "an" : "aus", loops, shots);
}
void pos_audio_menu_pause(int on, int keep)
{
    (void)keep;
    pos_audio_set_mode(on ? 4 : 0);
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
    PosSource *ps = &s_sources[handle];
    ps->pos[0] = x; ps->pos[1] = y; ps->pos[2] = z;
    alSource3f(ps->src, AL_POSITION, x, y, z);
}

void pos_audio_emitter_set_pitch(int handle, float pitch)
{
    if (!s_enabled || handle < 0 || handle >= MAX_POS_SOURCES) return;
    if (!s_sources[handle].in_use) return;
    if (pitch < 0.25f) pitch = 0.25f;
    if (pitch > 4.0f)  pitch = 4.0f;
    alSourcef(s_sources[handle].src, AL_PITCH, pitch);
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
static float dist3(const float a[3], const float b[3])
{
    float dx = a[0]-b[0], dy = a[1]-b[1], dz = a[2]-b[2];
    return sqrtf(dx*dx + dy*dy + dz*dz);
}

static void owner_follow(PosSource *ps)
{
    if (ps->owner < 0) return;
    ObjectManager *mgr = objman_get_global();
    GameObject *o = mgr ? objman_get(mgr, ps->owner) : NULL;
    if (!o) { ps->owner = -1; return; }
    if (o->flags & OBJ_FLAG_USE_WORLD_MATRIX) {
        ps->pos[0] = o->world_matrix[3];
        ps->pos[1] = o->world_matrix[7];
        ps->pos[2] = o->world_matrix[11];
    } else {
        ps->pos[0] = o->pos[0]; ps->pos[1] = o->pos[1]; ps->pos[2] = o->pos[2];
    }
    alSource3f(ps->src, AL_POSITION, ps->pos[0], ps->pos[1], ps->pos[2]);
}

/* Verdeckungsdaempfung -- FUN_8c0d2a70, 0x8c0d2cfc..0x8c0d2df0, aus den
 * Opcodes uebernommen statt aus dem Dekompilat (dessen Gleitkomma-Paare
 * Ghidra hier unbrauchbar verschraenkt).
 *
 * Die DC stellt ZWEI Segmentabfragen gegen denselben `.ACT`-Baum
 * (`DAT_8c148cb8`, hier `g_collision_tree`): erst Hoerer->Klang, und NUR
 * wenn die trifft, Klang->Hoerer. Der Sinn des zweiten, umgekehrten Aufrufs
 * war die offene Frage aus (384) -- er ist keine Wiederholung: beide
 * Abfragen liefern den JEWEILS NAECHSTEN Treffer von ihrem eigenen Anfang
 * aus, also die Vorderseite und die Rueckseite des Hindernisses. Ihr
 * Abstand ist dessen DICKE.
 *
 *     8c0d2d58  jsr  FUN_8c011526      ; d = |TrefferA - TrefferB|
 *     8c0d2d66  fmov @(32,r2),fr3      ; satz+0x20 = max_dist
 *     8c0d2d68  fdiv fr3,fr14          ; t = d / max_dist
 *     8c0d2d6c  fmov @r0,fr3           ; [0x8c0d2dc0] = 0.1
 *     8c0d2d6e  fcmp/gt fr14,fr3       ; 0.1 > t ?
 *     8c0d2d70  bt   0x8c0d2de0        ; ja -> daempfen
 *     ...                              ; nein -> Klang verstummt
 *     8c0d2de2  fmov @r0,fr3           ; [0x8c0d2df8] = 10.0
 *     8c0d2de6  fmul fr3,fr2           ; 10 * t
 *     8c0d2de8  fldi1 fr1
 *     8c0d2dea  fsub fr2,fr1           ; 1 - 10*t
 *     8c0d2df0  fmul fr2,fr13          ; Verstaerkung *= das
 *
 * Die beiden Konstanten sind dieselbe Zahl: bei t = 0.1 ist 1-10t genau 0.
 * Die Abschaltung ist also das Ende der Rampe, kein zweiter Schwellwert --
 * es gibt keinen Sprung. Bezugsmass ist `max_dist`, nicht eine absolute
 * Wandstaerke; eine Wand daempft einen weitreichenden Klang also weniger
 * als einen nahen. */
/* Die Abstandskurve der DC -- FUN_8c0d707c, aus den Opcodes uebernommen.
 * Aufgerufen wird sie in FUN_8c0d2a70 bei 0x8c0d2f38 als
 * `FUN_8c0d707c(satz, entfernung, satz+0x24 * satz+0x28)`; das Ergebnis
 * landet auf `satz+0x34`.
 *
 *     0x8c0d708e  Typ 9 oder 10          -> Verstaerkung unveraendert
 *     0x8c0d70b0  Verstaerkung <= 0      -> 0
 *     0x8c0d70be  d <= satz+0x1c         -> Verstaerkung unveraendert
 *     0x8c0d70d6  d >= satz+0x20         -> 0
 *     0x8c0d70e6  spanne = max - ref
 *     0x8c0d70ee  spanne - d
 *     0x8c0d70f6  + ref                  ->  max - d
 *     0x8c0d70fa  / spanne
 *     0x8c0d7102  * Verstaerkung
 *
 * Also LINEAR: `gain * (max - d) / (max - ref)`, innen und aussen geklemmt.
 * Das ist Wort fuer Wort OpenALs AL_LINEAR_DISTANCE_CLAMPED mit
 * Rolloff 1 -- und NICHT das voreingestellte
 * AL_INVERSE_DISTANCE_CLAMPED, das eine Hyperbel ist und nie 0 erreicht. */
float pos_audio_dc_distance_gain(float ref, float max, float d, float gain)
{
    if (!(gain > 0.0f)) return 0.0f;
    if (!(d > ref))     return gain;
    if (!(max > d))     return 0.0f;
    return gain * (max - d) / (max - ref);
}

/* Die beiden OpenAL-Modelle analytisch nachgerechnet -- die Bibliothek gibt
 * die gedaempfte Lautstaerke nicht heraus, wohl aber ihre Spezifikation die
 * Formeln. Der Punkt der linearen Variante ist, dass sie aus einer ANDEREN
 * Quelle stammt als `pos_audio_dc_distance_gain` (OpenAL-Spezifikation gegen
 * SH-4-Opcodes); dass beide Spalten gleich sind, ist deshalb eine Aussage
 * und keine Tautologie. */
static float al_inverse_clamped_gain(float ref, float max, float d, float gain)
{
    if (d < ref) d = ref;
    if (d > max) d = max;
    return gain * ref / (ref + 1.0f * (d - ref));
}

static float al_linear_clamped_gain(float ref, float max, float d, float gain)
{
    if (d < ref) d = ref;
    if (d > max) d = max;
    return gain * (1.0f - 1.0f * (d - ref) / (max - ref));
}

static int   s_occl_verbose;
static float occlusion_factor(const float from[3], const float to[3], float max_dist)
{
    if (max_dist <= 0.0f) return 1.0f;

    /* Die Kategorienmaske 0x800 steht in FUN_8c0d2a70 auf `+0x28` beider
     * Trefferaufzeichnungen (`mov.w #0x800; mov.w r2,@(0x124,r15)` bei
     * 0x8c0d2cfc und dieselbe Folge bei 0x8c0d2d26). Sie ist selektiv, nicht
     * dekorativ: im Weltbaum von E2_HQ_2 fuehren 311 von 790 Blaettern das
     * Bit. Ohne sie verdeckt auch Geometrie, die die DC hier gar nicht
     * abfragt. */
    /* (1255) both probes are FUN_8c0470da(_col, ., ., 0x8002, rec) at
     * 0x8c0d2d1a / 0x8c0d2d44: mode 2 = the ONE-SIDED walk FUN_8c046664
     * (bit 15 only changes how the dynamic phase reads its exclusion list).
     * HH_OCCL_ROM=0 = the old two-sided ray test. */
    static int rom = -1;
    if (rom < 0) { const char *e = getenv("HH_OCCL_ROM"); rom = !(e && e[0] == '0'); }
    ActHit a, b;
    int fa = rom ? asb_collision_query_segment_rom(from, to, 2, 0x800u, &a) : asb_collision_query_segment_masked(from, to, 0x800u, &a);
    int fb = fa ? (rom ? asb_collision_query_segment_rom(to, from, 2, 0x800u, &b) : asb_collision_query_segment_masked(to, from, 0x800u, &b)) : 0;
    {   static long n = 0, diff = 0, said = 0; static int on = -1;   /* HH_OCCL_STATS=1 */
        if (on < 0) on = getenv("HH_OCCL_STATS") != NULL;
        if (on) {
            ActHit a2, b2; float f1 = 1.0f, f2 = 1.0f;
            if (fa && fb) { float t = dist3(a.point, b.point) / max_dist; f1 = (0.1f > t) ? 1.0f - 10.0f * t : 0.0f; }
            int ga = rom ? asb_collision_query_segment_masked(from, to, 0x800u, &a2) : asb_collision_query_segment_rom(from, to, 2, 0x800u, &a2);
            int gb = ga ? (rom ? asb_collision_query_segment_masked(to, from, 0x800u, &b2) : asb_collision_query_segment_rom(to, from, 2, 0x800u, &b2)) : 0;
            if (ga && gb) { float t = dist3(a2.point, b2.point) / max_dist; f2 = (0.1f > t) ? 1.0f - 10.0f * t : 0.0f; }
            n++; if (fabsf(f1 - f2) > 0.01f) diff++;
            if (n % 2000 == 0 && said < 10) { said++; fprintf(stderr, "[verdeckung] %ld Abfragen, Faktor anders im anderen Weg: %ld\n", n, diff); }
        }
    }
    if (!fa || !fb) return 1.0f;

    float thick = dist3(a.point, b.point);
    float t = thick / max_dist;
    if (s_occl_verbose)
        fprintf(stderr, "[verdeckung] vorn (%.1f,%.1f,%.1f) hinten (%.1f,%.1f,%.1f)  "
                        "Dicke %.1f / max %.0f = %.4f  -> Faktor %.3f  "
                        "Material %u/%u  Strecke %.1f\n",
                a.point[0],a.point[1],a.point[2], b.point[0],b.point[1],b.point[2],
                thick, max_dist, t, (0.1f > t) ? 1.0f - 10.0f*t : 0.0f,
                a.material, b.material, dist3(from, to));
    if (!(0.1f > t)) return 0.0f;
    return 1.0f - 10.0f * t;
}

/* ---------------------------------------------------------------------
 * Lautstaerke setzen und ueberblenden -- API[379].
 *
 * Der DC-Unterbau sind drei Funktionen:
 *   FUN_8c0d6eb4(platz, wert)  setzt satz+0x24  (Modus 1)
 *   FUN_8c0d6f98(platz, wert)  setzt satz+0x28  (Modus 2)
 *   FUN_8c0d7172(platz, ziel, schritte, modus)  legt eine Rampe an
 * und der Bildtakt FUN_8c0d723e schrittet die 64 Rampen (Tabelle
 * 0x8c2cd428, Schrittweite 0xc: platz, ziel, restschritte, modus).
 *
 * Die beiden Setzer sind bis auf das Feld gleich: Wert auf [0,1] klemmen
 * (FUN_8c0d2768), mit dem ANDEREN Faktor multiplizieren, und
 *   Produkt == 0            -> FUN_8c0d4b9c: Klang anhalten
 *   vorher 0, jetzt groesser -> FUN_8c0d4a32: Klang neu anwerfen
 * Ein Ausblenden auf 0 beendet also wirklich, und ein Aufblenden von 0
 * startet wieder. */

#define MAX_VOL_RAMPS 64
typedef struct {
    int   handle;
    float target;
    short steps;
    short mode;      /* 0 = frei */
} VolRamp;
static VolRamp s_ramps[MAX_VOL_RAMPS];
static int     s_ramp_started, s_ramp_immediate;

static float clamp01(float v) { return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v); }

void pos_audio_set_volume(int handle, int mode, float value)
{
    if (seq_is_handle(handle)) { seq_set_volume(handle, mode, clamp01(value)); return; }
    if (!s_enabled || handle < 0 || handle >= MAX_POS_SOURCES) return;
    PosSource *ps = &s_sources[handle];
    if (!ps->in_use) return;

    value = clamp01(value);
    float other = (mode == 1) ? ps->vol_b : ps->vol_a;
    float before = ps->vol_a * ps->vol_b;
    float after  = value * other;

    if (mode == 1) ps->vol_a = value; else ps->vol_b = value;

    if (ps->held) {   /* (1782) 0x8c0d6ed0..0x8c0d6f70: only loops start and stop by their volume */
        if (ps->loop) {
            if (after == 0.0f) pos_audio_emitter_stop(handle);
            else if (!pos_audio_emitter_playing(handle)) { pos_audio_emitter_play(handle); return; }
        }
    } else if (after == 0.0f) {
        alSourceStop(ps->src);                       /* FUN_8c0d4b9c */
    } else if (before == 0.0f) {
        ALint st = 0;
        alGetSourcei(ps->src, AL_SOURCE_STATE, &st);
        if (st != AL_PLAYING) alSourcePlay(ps->src); /* FUN_8c0d4a32 */
    }
    source_place(ps, after);
}

/* FUN_8c0d7172: denselben Platz wiederfinden, sonst einen freien nehmen.
 * Die DC laeuft dabei in einen Ueberlauf, wenn beide Suchen scheitern (sie
 * schreibt dann auf Index 64); hier wird die Rampe in dem Fall schlicht
 * verworfen und gezaehlt. */
void pos_audio_volume_ramp(int handle, float target, int steps, int mode)
{
    handle = pos_audio_level_handle(handle);
    if (steps <= 0) { pos_audio_set_volume(handle, mode, target); s_ramp_immediate++; return; }

    int i;
    for (i = 0; i < MAX_VOL_RAMPS; i++) if (s_ramps[i].handle == handle && s_ramps[i].mode) break;
    if (i == MAX_VOL_RAMPS)
        for (i = 0; i < MAX_VOL_RAMPS; i++) if (s_ramps[i].mode == 0) break;
    if (i == MAX_VOL_RAMPS) return;

    s_ramps[i].handle = handle;
    s_ramps[i].target = target;
    s_ramps[i].steps  = (short)steps;
    s_ramps[i].mode   = (short)mode;
    s_ramp_started++;
}

/* FUN_8c0d723e, ein Bild: linear auf das Ziel zu, der letzte Schritt setzt
 * genau das Ziel, dann wird der Platz frei. */
static void volume_ramps_tick(void)
{
    for (int i = 0; i < MAX_VOL_RAMPS; i++) {
        VolRamp *r = &s_ramps[i];
        if (!r->mode) continue;
        int h = r->handle;
        float va = 0, vb = 0;
        if (!(seq_is_handle(h) ? seq_get_volume(h, &va, &vb) : pos_audio_emitter_volume(h, &va, &vb))) { r->mode = 0; continue; }

        float cur  = (r->mode == 1) ? va : vb;
        float next = cur + (r->target - cur) / (float)r->steps;
        r->steps--;
        if (r->steps == 0) next = r->target;
        pos_audio_set_volume(h, r->mode, next);
        if (r->steps == 0) r->mode = 0;
    }
}

void pos_audio_ramp_stats(int *active, int *started, int *immediate)
{
    if (active) {
        *active = 0;
        for (int i = 0; i < MAX_VOL_RAMPS; i++) if (s_ramps[i].mode) (*active)++;
    }
    if (started)   *started   = s_ramp_started;
    if (immediate) *immediate = s_ramp_immediate;
}

int pos_audio_emitter_volume(int handle, float *a, float *b)
{
    if (handle < 0 || handle >= MAX_POS_SOURCES || !s_sources[handle].in_use) return 0;
    if (a) *a = s_sources[handle].vol_a;
    if (b) *b = s_sources[handle].vol_b;
    return 1;
}

/* --- API[386]: the REVERB level with a ramp (todo (376), (1990)) ---
 * (481) had made it the volume of all effects: a level that sets 0.3 played
 * everything at 30 %, one that sets 0.0 nothing.  The chip says otherwise:
 * in the savestates every voice has DISDL 15 (dry, full) and IMXL =
 * int(11 * ramp).  0x8c02c516: 0.0 at boot.  HH_REVERB_OLD=1 = alt. */
static float s_sfx_level, s_sfx_target, s_sfx_rate;

static int reverb_old(void)
{
    static int v = -1;
    if (v < 0) { const char *e = getenv("HH_REVERB_OLD"); v = e && e[0] == '1'; }
    return v;
}

float pos_audio_sfx_level(void) { return s_sfx_level; }

/* 0x8c0d3bb8: rec+0x4a < 4 -> the voice feeds the DSP, else it stays dry */
/* makeup: what source_place() added to the gain and the bus must not get (0 = as last time) */
static void source_reverb(const PosSource *ps, float makeup)
{
    static float last[MAX_POS_SOURCES];
    int i = (int)(ps - s_sources);
    if (makeup > 0.0f) last[i] = makeup;
    reverb_attach(ps->src, ps->layer < 4, last[i] > 0.0f ? last[i] : 1.0f);
}

/* (1991) THE PAN, 0x8c0d3c56..0x8c0d3cb6 and 0x8c02df22:
 *     v = (1 - |fwd.x * d.x + fwd.z * d.z|) * distance / rec+0x20 (max)
 *     p = (int)(16 + 16 * v), v negated on the right-hand side
 * d the horizontal unit vector to the sound.  The AICA then turns ONE side
 * down by 3 dB a step |p - 16| and leaves the other at full: a sound close by
 * is nearly centred, one ahead or behind entirely.  Eight of eight voices in
 * the savestates carry exactly this step.  OpenAL laid every source at its
 * true angle: a full side from 60 degrees on, the centre 4.5 dB low, behind
 * another 3 dB low -- and MIRRORED: the world is left-handed ((661): the
 * picture is), OpenAL's is right-handed.
 * Kept in OpenAL: the source goes to the angle that gives the step's ratio,
 * at its own distance (so the distance model is untouched), with the gain
 * that brings the louder side to 1.0.  Table measured with a loopback device
 * in ALC_STEREO_BASIC_SOFT.  HH_PAN_OLD=1 = alt. */
static int pan_old(void)
{
    static int v = -1;
    if (v < 0) { const char *e = getenv("HH_PAN_OLD"); v = e && e[0] == '1'; }
    return v;
}
static const float k_pan[16][2] = {            /* angle, makeup */
    { 0.0000f, 1.6788f }, { 0.1363f, 1.4385f }, { 0.2677f, 1.2764f }, { 0.3900f, 1.1684f },
    { 0.5005f, 1.0976f }, { 0.5979f, 1.0522f }, { 0.6821f, 1.0239f }, { 0.7536f, 1.0070f },
    { 0.8135f, 0.9976f }, { 0.8632f, 0.9929f }, { 0.9039f, 0.9912f }, { 0.9369f, 0.9912f },
    { 0.9632f, 0.9920f }, { 0.9840f, 0.9932f }, { 1.0002f, 0.9945f }, { 1.0472f, 1.0000f },
};

/* the AICA step: > 0 = the right side louder, 0 = centre */
static int pan_step(const PosSource *ps, float dist)
{
    const float *f = s_listen_fwd;
    float dx = ps->pos[0] - s_listener[0], dz = ps->pos[2] - s_listener[2], h = sqrtf(dx*dx + dz*dz);
    if (h <= 0.0f || ps->max_dist <= 0.0f) return 0;
    dx /= h; dz /= h;
    float v = (1.0f - fabsf(f[0]*dx + f[2]*dz)) * dist / ps->max_dist;
    if (v < 0.0f) v = 0.0f;
    if (v > 1.0f) v = 1.0f;
    int right = dx * f[2] - dz * f[0] > 0.0f;
    int p = (int)(16.0f + 16.0f * (right ? -v : v));
    if (p > 31) p = 31;
    int step = 16 - p;                         /* chip: 16 - p below 16, p above */
    return step > 15 ? 15 : step;
}

static int s_pan_solo = -1;                    /* HH_PAN_TEST: only this one is heard */
static void source_place(PosSource *ps, float g)
{
    if (s_pan_solo >= 0 && ps != &s_sources[s_pan_solo]) g = 0.0f;
    if (pan_old()) { alSourcef(ps->src, AL_GAIN, g); source_reverb(ps, 1.0f); return; }
    int step = 0;
    if (ps->world) {
        float d[3] = { ps->pos[0] - s_listener[0], ps->pos[1] - s_listener[1], ps->pos[2] - s_listener[2] };
        float dist = sqrtf(d[0]*d[0] + d[1]*d[1] + d[2]*d[2]);
        const float *f = s_listen_fwd;
        float h = sqrtf(f[0]*f[0] + f[2]*f[2]);
        step = pan_step(ps, dist);
        if (h > 1e-4f) {
            /* OpenAL's right for this listener = fwd x up = (-f.z, 0, f.x) */
            float a = k_pan[abs(step)][0] * (step < 0 ? -1.0f : 1.0f), c = cosf(a), s = sinf(a) / h;
            if (dist < 1.0f) dist = 1.0f;
            alSource3f(ps->src, AL_POSITION, s_listener[0] + dist * (c * f[0] - s * f[2]),
                       s_listener[1] + dist * c * f[1], s_listener[2] + dist * (c * f[2] + s * f[0]));
        }
    }
    float m = k_pan[abs(step)][1];
    if (getenv("HH_PAN_TRACE")) {
        static int last[MAX_POS_SOURCES]; int i = (int)(ps - s_sources);
        if (last[i] != step + 100) { last[i] = step + 100; fprintf(stderr, "[pan] %d '%s' Stufe %+d (rechts +), Blick (%.2f %.2f %.2f)\n", i, ps->name, step, s_listen_fwd[0], s_listen_fwd[1], s_listen_fwd[2]); }
    }
    alSourcef(ps->src, AL_MAX_GAIN, 2.0f);
    alSourcef(ps->src, AL_GAIN, g * m);
    source_reverb(ps, m);
}

static void sfx_level_apply(void)                     /* FUN_8c02e3c8 */
{
    if (reverb_old()) { if (s_enabled) alListenerf(AL_GAIN, s_sfx_level); return; }
    if (!reverb_set_level((int)(11.0f * s_sfx_level))) return;
    for (int i = 0; i < MAX_POS_SOURCES; i++)
        if (s_sources[i].in_use) source_reverb(&s_sources[i], 0.0f);
    if (getenv("HH_REVERB_TRACE")) fprintf(stderr, "[reverb] Rampe %.2f -> Pegel %d\n", s_sfx_level, reverb_level());
}

void pos_audio_set_sfx_level(float target, int frames)
{
    if (target < 0.0f) target = 0.0f;
    if (target > 1.0f) target = 1.0f;
    s_sfx_target = target;
    if (frames <= 0) {                 /* FUN_8c0c8a78s Sofortzweig */
        s_sfx_level = target;
        s_sfx_rate  = 0.0f;
    } else {
        s_sfx_rate = (target - s_sfx_level) / (float)frames;
    }
    sfx_level_apply();
}

/* FUN_8c0c8ad4: on by the rate each tick, clamped at the target. */
static void sfx_level_step(void)
{
    if (s_sfx_rate == 0.0f) return;
    s_sfx_level += s_sfx_rate;
    if ((s_sfx_rate > 0.0f && s_sfx_level >= s_sfx_target) ||
        (s_sfx_rate < 0.0f && s_sfx_level <= s_sfx_target)) {
        s_sfx_level = s_sfx_target;
        s_sfx_rate  = 0.0f;
    }
    sfx_level_apply();
}

void pos_audio_tick(void)
{
    sfx_level_step();

    if (!s_enabled) return;
    {   /* HH_SND_DUMP=<frame>: every source once, to match the DC's pool (.claude/work/klangvgl.py) */
        static long at = -2; if (at == -2) { const char *e = getenv("HH_SND_DUMP"); at = e ? atol(e) : -1; }
        if (at >= 0 && (long)kmyGetFrameCount() >= at) { at = -1;
            for (int i = 0; i < MAX_POS_SOURCES; i++) { const PosSource *q = &s_sources[i]; if (!q->in_use) continue;
                fprintf(stderr, "[snd] %d|%s|%.0f|%.0f|%.0f|%.0f|%.0f|%.3f|%.3f|%d|%d|%d|%d\n", i, q->name, q->pos[0], q->pos[1], q->pos[2],
                        q->ref_dist, q->max_dist, q->vol_a, q->vol_b, q->world, q->layer, q->loop, pos_audio_emitter_playing(i)); } }
    }
    {   /* HH_PAN_TEST="<name>:<right>:<ahead>:<max>" -- (1991) test aid: a loop that many
         * units to the right of the PICTURE and ahead of the camera, frame after frame */
        static int h = -2; static float rt, ah, mx; static char nm[64];
        if (h == -2) { const char *e = getenv("HH_PAN_TEST"); h = e && sscanf(e, "%63[^:]:%f:%f:%f", nm, &rt, &ah, &mx) == 4 ? -3 : -1; }
        if (h == -3 && kmyGetFrameCount() > 60) h = pos_audio_emitter_start(nm, 0, 0, 0, mx * 0.9f, mx, 0.5f, 1, 1);
        if (h >= 0) {
            const float *f = s_listen_fwd; float n = sqrtf(f[0]*f[0] + f[2]*f[2]);
            s_pan_solo = h;
            if (s_stream_src) alSourceStop(s_stream_src);
            s_sources[h].pos[0] = s_listener[0] + (rt * f[2] + ah * f[0]) / n;
            s_sources[h].pos[1] = s_listener[1];
            s_sources[h].pos[2] = s_listener[2] + (-rt * f[0] + ah * f[2]) / n;
            if (pan_old()) alSource3f(s_sources[h].src, AL_POSITION, s_sources[h].pos[0], s_sources[h].pos[1], s_sources[h].pos[2]);
        }
    }
    ObjectManager *mgr = objman_get_global();

    static int occl_on = -1;
    if (occl_on < 0) { const char *e = getenv("HH_OCCL"); occl_on = (e && e[0]=='0') ? 0 : 1; }

    /* Rampen zuerst: die Lautstaerke dieses Bildes soll die neue sein, nicht
     * die des vorigen. */
    static int fade_on = -1;
    if (fade_on < 0) { const char *e = getenv("HH_FADE"); fade_on = (e && e[0]=='0') ? 0 : 1; }
    if (fade_on) volume_ramps_tick();

    s_tick_world = s_tick_far = s_tick_occluded = s_tick_damped = 0;
    { const char *v = getenv("HH_OCCL_DUMP"); s_occl_verbose = (v && v[0]=='1'); }
    { const char *v = getenv("HH_CURVE_DUMP"); s_curve_verbose = (v && v[0]=='1'); }
    s_tick_min_factor = 1.0f;

    for (int i = 0; i < MAX_POS_SOURCES; i++) {
        PosSource *ps = &s_sources[i];
        if (!ps->in_use) continue;

        if (ps->held && !pos_audio_emitter_playing(i)) continue;   /* (1782) 0x8c0d2a94: neither playing nor pending */

        /* 1. Besitzer nachziehen (FUN_8c0d2a70s erster Schritt). */
        owner_follow(ps);

        /* Nicht raeumliche Emitter (Typ 9/10) laufen ungedaempft weiter --
         * die DC nimmt fuer sie denselben Zweig ohne Entfernung und ohne
         * Sichtlinie. */
        if (!ps->world) {
            /* Typ 9/10: keine Entfernung, keine Sichtlinie -- aber die
             * Lautstaerkefaktoren gelten (FUN_8c0d707c gibt fuer sie die
             * Verstaerkung unveraendert zurueck). */
            source_place(ps, ps->vol_a * ps->vol_b);
            continue;
        }
        s_tick_world++;

        /* 2. Entfernungsabschaltung gegen satz+0x20. OpenALs eigenes
         * Abstandsmodell klemmt nur, es verstummt nicht -- ohne das hier
         * bleibt jenseits von `max_dist` ein Bodensatz stehen, den die DC
         * nicht hat. */
        float g = ps->vol_a * ps->vol_b;
        float d = dist3(s_listener, ps->pos);
        if (!(d < ps->max_dist)) {
            g = 0.0f;
            s_tick_far++;
        } else if (occl_on) {
            float f = occlusion_factor(s_listener, ps->pos, ps->max_dist);
            if (f <= 0.0f)      { s_tick_occluded++; g = 0.0f; }
            else if (f < 1.0f)  { s_tick_damped++;   g *= f; }
            if (f < s_tick_min_factor) s_tick_min_factor = f;
        }
        if (s_curve_verbose)
            fprintf(stderr, "[kurve] Emitter %d: d=%.0f ref=%.0f max=%.0f  "
                            "DC %.3f  AL-linear %.3f  AL-invers %.3f%s\n",
                    i, d, ps->ref_dist, ps->max_dist,
                    pos_audio_dc_distance_gain(ps->ref_dist, ps->max_dist, d, g),
                    al_linear_clamped_gain (ps->ref_dist, ps->max_dist, d, g),
                    al_inverse_clamped_gain(ps->ref_dist, ps->max_dist, d, g),
                    (fabsf(pos_audio_dc_distance_gain(ps->ref_dist, ps->max_dist, d, g)
                         - al_linear_clamped_gain(ps->ref_dist, ps->max_dist, d, g))
                     > 1e-6f) ? "   ABWEICHUNG" : "");
        source_place(ps, g);
    }
}

const float *pos_audio_listener(void) { return s_listener; }

int pos_audio_distance_model(void)
{
    if (!s_enabled) return 0;
    return (int)alGetInteger(AL_DISTANCE_MODEL);
}

void pos_audio_tick_stats(int *world, int *far_away, int *occluded,
                          int *damped, float *min_factor)
{
    if (world)      *world      = s_tick_world;
    if (far_away)   *far_away   = s_tick_far;
    if (occluded)   *occluded   = s_tick_occluded;
    if (damped)     *damped     = s_tick_damped;
    if (min_factor) *min_factor = s_tick_min_factor;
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
        memcpy(before, ps->pos, sizeof before);     /* (1991) AL_POSITION is the pan angle */

        const float dx = 1000.0f, dy = 250.0f, dz = -500.0f;
        int wm = (o->flags & OBJ_FLAG_USE_WORLD_MATRIX) != 0;
        float save[3];
        if (wm) { save[0]=o->world_matrix[3]; save[1]=o->world_matrix[7]; save[2]=o->world_matrix[11];
                  o->world_matrix[3]+=dx; o->world_matrix[7]+=dy; o->world_matrix[11]+=dz; }
        else    { save[0]=o->pos[0]; save[1]=o->pos[1]; save[2]=o->pos[2];
                  o->pos[0]+=dx; o->pos[1]+=dy; o->pos[2]+=dz; }

        pos_audio_tick();
        memcpy(after, ps->pos, sizeof after);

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

int pos_audio_ramp_selftest(const char *tag, float target, int steps)
{
    if (!s_enabled || steps <= 0) return 0;
    for (int h = 0; h < MAX_POS_SOURCES; h++) {
        if (!s_sources[h].in_use) continue;
        float save_a = s_sources[h].vol_a, save_b = s_sources[h].vol_b;

        pos_audio_volume_ramp(h, target, steps, 1);
        fprintf(stderr, "%s Blende Emitter %d: vol_a %.3f -> %.3f ueber %d Bilder\n",
                tag, h, save_a, target, steps);
        for (int f = 0; f < steps + 1; f++) {
            ALfloat g = 0.0f;
            alGetSourcef(s_sources[h].src, AL_GAIN, &g);
            fprintf(stderr, "%s   Bild %d: vol_a=%.4f vol_b=%.4f  AL_GAIN=%.4f\n",
                    tag, f, s_sources[h].vol_a, s_sources[h].vol_b, g);
            volume_ramps_tick();
        }
        int rest = 0;
        pos_audio_ramp_stats(&rest, NULL, NULL);
        fprintf(stderr, "%s   danach: vol_a=%.4f (Ziel %.4f), offene Rampen %d\n",
                tag, s_sources[h].vol_a, target, rest);

        s_sources[h].vol_a = save_a; s_sources[h].vol_b = save_b;
        source_place(&s_sources[h], save_a * save_b);
        return 1;
    }
    fprintf(stderr, "%s Blende: kein belegter Emitter, nicht getestet\n", tag);
    return 0;
}

/* (1934) The level's own sounds, WSND, reader FUN_8c0bc45c: entry i of the file is
 * slot i of the pool, and the scripts name it by that number (API[369]/[375]/[379]:
 * the garage's car horn is 91, Leila's door 6 and 7).  ".wav" = a sample
 * (FUN_8c0d4294), ".seq" = a sequence (FUN_8c0d468a), 0x8c0bc6c8 / 0x8c0bc76c; then
 * the pitch in cents (FUN_8c0d6e94), the layer, loop, and whether it starts by
 * itself (FUN_8c0d4a32) or waits (FUN_8c0d4b9c).  The port knew samples only and
 * started every one.  HH_WSND_OLD=1 = alt. */
static int s_level_seq[MAX_POS_SOURCES];      /* 0 = none, else the sequence handle */
int pos_audio_level_handle(int h) { return h >= 0 && h < MAX_POS_SOURCES && s_level_seq[h] ? s_level_seq[h] : h; }
void pos_audio_add_level_sound(const char *name, float x, float y, float z, float ref_dist, float max_dist,
                               float gain, int cents, int layer, int loop, int start)
{
    static int old = -1;
    if (old < 0) { const char *e = getenv("HH_WSND_OLD"); old = e && e[0] == '1'; }
    if (old) { pos_audio_add_source(name, x, y, z, ref_dist, max_dist, gain, 1); return; }
    if (!s_enabled) return;
    size_t n = strlen(name);
    int slot = -1, seq = 0; float pitch = powf(2.0f, (float)cents / 1200.0f);
    if (n > 4 && !strcasecmp(name + n - 4, ".seq")) {
        char path[320]; SeqSound q;
        snprintf(path, sizeof path, "HEADHUNTER\\SAMPLES\\%.*s.SEQ", (int)(n - 4), name);
        if (seq_load(path, &q) && q.entry_count > 0) {
            seq = seq_create(&q, x, y, z, ref_dist, max_dist, gain, loop, 1, layer);
            if (seq >= 0) seq_set_level(seq, pitch, start); else seq = 0;
        }
    } else slot = start_source(name, x, y, z, ref_dist, max_dist, gain, loop, 1, 0, 1);
    if (slot < 0) {                           /* keep the numbers: a slot without a buffer */
        if ((slot = claim_slot()) < 0) return;
        PosSource *ps = &s_sources[slot];
        memset(ps, 0, sizeof *ps);
        alGenSources(1, &ps->src);
        ps->in_use = ps->held = ps->stopped = 1; ps->owner = -1;
        snprintf(ps->name, sizeof ps->name, "%s", name);
    } else {
        s_sources[slot].layer = layer;
        source_place(&s_sources[slot], s_sources[slot].vol_a * s_sources[slot].vol_b);
        if (cents) pos_audio_emitter_set_pitch(slot, pitch);
        if (start) pos_audio_emitter_play(slot);
    }
    s_level_seq[slot] = seq;
    if (getenv("HH_WSND_TRACE"))
        fprintf(stderr, "[wsnd] %d '%s'%s%s%s, %d cent, Schicht %d\n", slot, name, seq ? " Sequenz" : "",
                loop ? " Schleife" : "", start ? " laeuft" : " wartet", cents, layer);
}

void pos_audio_clear_sources(void)
{
    memset(s_level_seq, 0, sizeof s_level_seq);
    seq_level_clear();
    s_snd_mode = 0;   /* (1351) FUN_8c0954b4, the level start: FUN_8c0d7918(0) */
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
    memset(s_ramps, 0, sizeof(s_ramps));
}

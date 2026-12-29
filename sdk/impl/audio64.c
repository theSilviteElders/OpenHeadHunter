#include "audio64.h"
#include "vfs.h"
#include "adpcm.h"
#include "ahf_manager.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <SDL2/SDL.h>

// ------------------------------------------------------------------
// Audio system configuration
// ------------------------------------------------------------------
#define MAX_CHANNELS      16
#define SAMPLE_RATE       44100
#define OUTPUT_CHANNELS   2   // stereo output
#define BUFFER_SAMPLES    2048

// ------------------------------------------------------------------
// Per-channel sound state
// ------------------------------------------------------------------
typedef enum {
    CH_STOPPED = 0,
    CH_PLAYING,
    CH_LOOPING,
    CH_PAUSED,
} ChannelState;

typedef struct {
    int16_t  *pcm_data;       // decoded PCM samples (mono)
    int       pcm_length;     // total sample count

    int       read_cursor;    // current playback position (samples)
    int       loop_start;
    int       loop_end;

    int       pan;            // 0-128 (64=center)
    int       volume;         // 0-255

    ChannelState state;
    int       in_use;
} AudioChannel;

/* Die Musikquelle -- siehe audio64.h. Getrennt von den 16 Kanaelen, weil sie
 * stereo ist und stroemend geliefert wird. */
static A64MusicPull  g_music_pull = NULL;
static A64MusicPull  g_alert_pull = NULL;        /* (1764) */
static int           g_music_vol = 160;          /* etwas unter den Effekten */
static unsigned long g_music_frames = 0;
static int16_t       g_music_buf[BUFFER_SAMPLES * 2];

static struct {
    AudioChannel channels[MAX_CHANNELS];
    SDL_AudioDeviceID dev;
    SDL_AudioSpec spec;
    int initialized;
} g_audio;

// ------------------------------------------------------------------
static volatile int g_mono;   /* (1163) _acSystemSetStereoOrMono */
void acSystemSetStereoOrMono(int mono) { g_mono = mono ? 1 : 0; }
int  hh_audio_mono(void)              { return g_mono; }

// SDL audio callback — mix all active channels to stereo output
// ------------------------------------------------------------------
static void audio_callback(void *userdata, uint8_t *stream, int len)
{
    (void)userdata;
    int16_t *out = (int16_t *)stream;
    int samples = len / 4; // stereo 16-bit = 4 bytes per frame

    memset(out, 0, len);

    /* Musik zuerst, damit die Effekte darauf addiert werden. */
    if (g_music_pull && samples > 0) {
        long want = samples;
        if (want > BUFFER_SAMPLES) want = BUFFER_SAMPLES;
        long got = g_music_pull(g_music_buf, want);
        if (got > 0) {
            g_music_frames += (unsigned long)got;
            for (long i = 0; i < got; i++) {
                out[i * 2]     = (int16_t)((int32_t)g_music_buf[i * 2]     * g_music_vol / 255);
                out[i * 2 + 1] = (int16_t)((int32_t)g_music_buf[i * 2 + 1] * g_music_vol / 255);
            }
        }
    }

    if (g_alert_pull && samples > 0) {            /* (1764) */
        long want = samples > BUFFER_SAMPLES ? BUFFER_SAMPLES : samples;
        long got = g_alert_pull(g_music_buf, want);
        for (long i = 0; i < got * 2; i++) {
            int32_t v = (int32_t)out[i] + g_music_buf[i];
            out[i] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
        }
    }

    for (int ch = 0; ch < MAX_CHANNELS; ch++) {
        AudioChannel *c = &g_audio.channels[ch];
        if (!c->in_use || (c->state != CH_PLAYING && c->state != CH_LOOPING))
            continue;

        if (c->state == CH_LOOPING && c->read_cursor >= c->loop_end) {
            if (c->loop_start < c->loop_end)
                c->read_cursor = c->loop_start;
            else
                c->read_cursor = 0;
        }

        for (int i = 0; i < samples; i++) {
            if (c->read_cursor >= c->pcm_length) {
                if (c->state == CH_LOOPING && c->loop_start < c->pcm_length)
                    c->read_cursor = c->loop_start;
                else {
                    c->state = CH_STOPPED;
                    break;
                }
            }

            int16_t s = c->pcm_data[c->read_cursor++];
            s = (int16_t)((int32_t)s * c->volume / 255);

            // Simple pan: left/right volume scaling
            float pan_l = (c->pan <= 64) ? 1.0f : (128 - c->pan) / 64.0f;
            float pan_r = (c->pan >= 64) ? 1.0f : c->pan / 64.0f;

            int idx = i * 2;
            out[idx]     = (int16_t)(out[idx]     + s * pan_l);
            out[idx + 1] = (int16_t)(out[idx + 1] + s * pan_r);
        }
    }
    if (g_mono)   /* (1163) mono: both sides carry the mean */
        for (int i = 0; i < samples; i++) {
            int16_t m = (int16_t)(((int32_t)out[i * 2] + out[i * 2 + 1]) / 2);
            out[i * 2] = out[i * 2 + 1] = m;
        }
}

// ------------------------------------------------------------------
// Audio file loading — parse ADP/WAV header, decode ADPCM to PCM
// ------------------------------------------------------------------
/* (449) Der Rumpf, herausgezogen: dieselben Bytes kommen jetzt aus zwei
 * Quellen. Die Cutscene-Tonrufe liegen LOSE unter `STREAMS/` und nicht in
 * einem `.AHF` -- die Konsole ruft dafuer `ADXT_StartFname`, also einen
 * Dateinamen-Abspieler, keinen Archivzugriff. */
static int16_t *decode_adp_buffer(const uint8_t *data, int sz,
                                  int *out_samples, int *out_rate, int *out_channels)
{
    *out_samples = 0;
    if (out_rate) *out_rate = 22050;
    if (out_channels) *out_channels = 1;
    if (!data || sz < 48) return NULL;

    int bits8 = 0;                                 /* (2010) */
    /* Abtastrate aus dem `fmt `-Block. Die Archivklaenge liegen bei 22050,
     * die Stroeme unter `STREAMS/` bei 44100 -- wer das fest verdrahtet,
     * spielt die eine Sorte doppelt so schnell ab. */
    for (int j = 12; j + 16 < sz; j++) {
        if (data[j]=='f' && data[j+1]=='m' && data[j+2]=='t' && data[j+3]==' ') {
            int rate = 0;
            unsigned short ch = 0;
            memcpy(&ch, data + j + 10, 2);
            memcpy(&rate, data + j + 12, 4);
            if (out_rate && rate > 0 && rate <= 96000) *out_rate = rate;
            /* (463) Die Kanalzahl stand bisher nirgends. 27 der 118
             * RIFF-Stroeme unter `STREAMS/` sind ZWEIKANALIG, und der Dekoder
             * unten kennt nur einen Praediktor -- wer sie trotzdem als Mono
             * durchreicht, bekommt die doppelte Laenge und Rauschen. */
            if (out_channels && (ch == 1 || ch == 2)) *out_channels = (int)ch;
            /* (2010) FUN_8c02c628: the bit width comes from the header too;
             * 8-bit samples are plain PCM moved by 0x80 (26 archive sounds,
             * mostly Angela's footsteps).  HH_ADP_RATE_OLD=1 = alt. */
            unsigned short bw = 0;
            if (j + 24 <= sz) memcpy(&bw, data + j + 22, 2);
            const char *old = getenv("HH_ADP_RATE_OLD");
            bits8 = bw == 8 && ch == 1 && !(old && old[0] == '1');
            break;
        }
    }

    // Parse WAV-like header — scan for "data" chunk (more robust than
    // iterating chunks, since some ADP files have padding between chunks)
    int data_offset = 0, data_size = 0;
    for (int j = 12; j + 8 < sz; j++) {
        if (data[j]=='d' && data[j+1]=='a' && data[j+2]=='t' && data[j+3]=='a') {
            data_offset = j + 8;
            memcpy(&data_size, data + j + 4, 4);
            break;
        }
    }

    if (data_offset == 0 || data_size < 2) return NULL;

    if (bits8) {
        if (data_size > sz - data_offset) data_size = sz - data_offset;
        int16_t *p8 = (int16_t *)malloc((size_t)data_size * sizeof(int16_t));
        if (!p8) return NULL;
        for (int k = 0; k < data_size; k++) p8[k] = (int16_t)((data[data_offset + k] - 0x80) * 256);
        *out_samples = data_size;
        return p8;
    }

    // Decode ADPCM to PCM (1 byte = 2 ADPCM samples)
    int max_samples = data_size * 2;
    int16_t *pcm = (int16_t *)malloc(max_samples * sizeof(int16_t));
    if (!pcm) return NULL;

    int chans = (out_channels && *out_channels == 2) ? 2 : 1;
    int decoded = (chans == 2)
                ? adpcm_decode_stereo(data + data_offset, data_size, pcm, max_samples)
                : adpcm_decode(data + data_offset, data_size, pcm, max_samples);
    if (decoded <= 0) {
        free(pcm);
        return NULL;
    }

    *out_samples = decoded;
    return pcm;
}

static int16_t *load_adp_from_ahf(const char *path, int *out_samples, int *out_rate)
{
    *out_samples = 0;
    if (!game_ahf_find_entry(path)) return NULL;
    return decode_adp_buffer((const uint8_t *)game_ahf_entry_data(),
                             game_ahf_entry_size(), out_samples, out_rate, NULL);
}

int16_t *audio64_decode_adp_file(const char *fs_path, int *out_samples, int *out_rate,
                                 int *out_channels)
{
    *out_samples = 0;
    FILE *f = hh_fopen(fs_path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz <= 48 || sz > (32 << 20)) { fclose(f); return NULL; }
    uint8_t *buf = (uint8_t *)malloc((size_t)sz);
    if (!buf || fread(buf, 1, (size_t)sz, f) != (size_t)sz) { free(buf); fclose(f); return NULL; }
    fclose(f);
    int16_t *pcm = decode_adp_buffer(buf, (int)sz, out_samples, out_rate, out_channels);
    free(buf);
    return pcm;
}

// ------------------------------------------------------------------
// Audio64 API implementation
// ------------------------------------------------------------------

int a64FileInit(void)
{
    if (g_audio.initialized) return 0;

    memset(&g_audio, 0, sizeof(g_audio));

    SDL_AudioSpec want;
    memset(&want, 0, sizeof(want));
    want.freq = SAMPLE_RATE;
    want.format = AUDIO_S16SYS;
    want.channels = OUTPUT_CHANNELS;
    want.samples = BUFFER_SAMPLES;
    want.callback = audio_callback;

    g_audio.dev = SDL_OpenAudioDevice(NULL, 0, &want, &g_audio.spec, SDL_AUDIO_ALLOW_ANY_CHANGE);
    if (!g_audio.dev) {
        fprintf(stderr, "[audio64] SDL_OpenAudioDevice failed: %s\n", SDL_GetError());
        return -1;
    }

    g_audio.initialized = 1;
    SDL_PauseAudioDevice(g_audio.dev, 0);
    fprintf(stderr, "[audio64] Initialized: %d Hz, %d channels, buffer=%d\n",
            g_audio.spec.freq, g_audio.spec.channels, g_audio.spec.samples);
    return 0;
}

void a64SetAlertSource(A64MusicPull pull)
{
    if (g_audio.initialized) SDL_LockAudioDevice(g_audio.dev);
    g_alert_pull = pull;
    if (g_audio.initialized) SDL_UnlockAudioDevice(g_audio.dev);
}

void a64SetMusicSource(A64MusicPull pull)
{
    if (g_audio.initialized) SDL_LockAudioDevice(g_audio.dev);
    g_music_pull = pull;
    if (g_audio.initialized) SDL_UnlockAudioDevice(g_audio.dev);
}

void a64SetMusicVolume(int vol255)
{
    if (vol255 < 0) vol255 = 0;
    if (vol255 > 255) vol255 = 255;
    g_music_vol = vol255;
}

int a64GetMusicVolume(void) { return g_music_vol; }

unsigned long a64MusicFramesPulled(void) { return g_music_frames; }

int a64GetDeviceRate(void)
{
    return g_audio.initialized ? g_audio.spec.freq : 0;
}

int a64FileOpen(const char *name, int mode)
{
    (void)name;
    (void)mode;
    // Not used — we load through AHF directly
    return -1;
}

int a64FileRead(int fd, void *buf, int size)
{
    (void)fd;
    (void)buf;
    (void)size;
    return 0;
}

// ------------------------------------------------------------------
// CD audio
// ------------------------------------------------------------------
void acCdSetPan(int pan) { (void)pan; }

// ------------------------------------------------------------------
// Digital sound channels
// ------------------------------------------------------------------
int acDigiClose(int ch)
{
    if (ch < 0 || ch >= MAX_CHANNELS) return -1;
    SDL_LockAudioDevice(g_audio.dev);
    AudioChannel *c = &g_audio.channels[ch];
    if (c->pcm_data) free(c->pcm_data);
    memset(c, 0, sizeof(*c));
    SDL_UnlockAudioDevice(g_audio.dev);
    return 0;
}

void acDigiMultiSetMask(int mask) { (void)mask; }

int acDigiRequestEvent(int ch, int event)
{
    if (ch < 0 || ch >= MAX_CHANNELS) return -1;
    AudioChannel *c = &g_audio.channels[ch];

    SDL_LockAudioDevice(g_audio.dev);

    switch (event) {
    case 0: // PLAY
        if (c->in_use && c->pcm_data) {
            c->read_cursor = 0;
            c->state = CH_PLAYING;
        }
        break;
    case 1: // STOP
        c->state = CH_STOPPED;
        c->read_cursor = 0;
        break;
    case 2: // PAUSE
        if (c->state == CH_PLAYING) c->state = CH_PAUSED;
        break;
    case 3: // RESUME
        if (c->state == CH_PAUSED) c->state = CH_PLAYING;
        break;
    case 4: // LOOP
        if (c->in_use && c->pcm_data) {
            c->read_cursor = 0;
            c->state = CH_LOOPING;
        }
        break;
    default:
        break;
    }

    SDL_UnlockAudioDevice(g_audio.dev);
    return 0;
}

void acDigiSetLoopPoints(int ch, int start, int end)
{
    if (ch < 0 || ch >= MAX_CHANNELS) return;
    SDL_LockAudioDevice(g_audio.dev);
    g_audio.channels[ch].loop_start = start;
    g_audio.channels[ch].loop_end = end;
    SDL_UnlockAudioDevice(g_audio.dev);
}

void acDigiSetPan(int ch, int pan)
{
    if (ch < 0 || ch >= MAX_CHANNELS) return;
    SDL_LockAudioDevice(g_audio.dev);
    g_audio.channels[ch].pan = pan;
    SDL_UnlockAudioDevice(g_audio.dev);
}

// ------------------------------------------------------------------
// Sound loading helper (non-standard, for port use)
// ------------------------------------------------------------------
// Load an ADP file from AHF into a channel; returns channel index or -1.
int a64LoadSound(const char *ahf_path)
{
    if (!g_audio.initialized) {
        fprintf(stderr, "[audio64] not initialized\n");
        return -1;
    }

    int samples = 0;
    int rate = SAMPLE_RATE;
    int16_t *pcm = load_adp_from_ahf(ahf_path, &samples, &rate);
    if (pcm && rate > 0 && rate < SAMPLE_RATE) {   /* (2010) the mixer runs at 44100 */
        int step = SAMPLE_RATE / rate;
        int16_t *up = (int16_t *)malloc((size_t)samples * step * sizeof(int16_t));
        if (up) {
            for (int k = 0; k < samples; k++) {
                int nx = k + 1 < samples ? pcm[k + 1] : pcm[k];
                for (int q = 0; q < step; q++) up[k * step + q] = (int16_t)(pcm[k] + (nx - pcm[k]) * q / step);
            }
            free(pcm); pcm = up; samples *= step;
        }
    }
    if (!pcm) {
        fprintf(stderr, "[audio64] failed to load: %s\n", ahf_path);
        return -1;
    }

    // Find free channel
    int ch = -1;
    for (int i = 0; i < MAX_CHANNELS; i++) {
        if (!g_audio.channels[i].in_use) {
            ch = i;
            break;
        }
    }
    if (ch < 0) {
        fprintf(stderr, "[audio64] no free channels\n");
        free(pcm);
        return -1;
    }

    SDL_LockAudioDevice(g_audio.dev);
    g_audio.channels[ch].pcm_data = pcm;
    g_audio.channels[ch].pcm_length = samples;
    g_audio.channels[ch].read_cursor = 0;
    g_audio.channels[ch].loop_start = 0;
    g_audio.channels[ch].loop_end = samples;
    g_audio.channels[ch].pan = 64;
    g_audio.channels[ch].volume = 255;
    g_audio.channels[ch].state = CH_STOPPED;
    g_audio.channels[ch].in_use = 1;
    SDL_UnlockAudioDevice(g_audio.dev);

    return ch;
}

// ------------------------------------------------------------------
// MIDI
// ------------------------------------------------------------------
int  acMidiRequestEvent(int ch, int event) { (void)ch; (void)event; return 0; }
void acMidiStop(int ch) { (void)ch; }

// ------------------------------------------------------------------
// DSP
// ------------------------------------------------------------------
void acDspInstallOutputMixer(void *mixer) { (void)mixer; }
void acG2ClearDspRegisters(void) {}
int  acG2FifoCheck(void) { return 0; }
uint32_t acG2ReadLong(int ofs) { (void)ofs; return 0; }
void acG2WriteLong(int ofs, uint32_t v) { (void)ofs; (void)v; }
void acG2SetHostCommand(uint32_t c) { (void)c; }

// ------------------------------------------------------------------
// ARM interface
// ------------------------------------------------------------------
void acIntInstallArmInterruptHandler(void *hnd) { (void)hnd; }
void acIntInstallCallbackHandler(void *cb) { (void)cb; }
void acIntSetMessagingMode(int mode) { (void)mode; }
void acIntShutdown(void) {}

// ------------------------------------------------------------------
// System
// ------------------------------------------------------------------
void acErrorSet(int e) { (void)e; }
int  acSystemGetDriverRevision(void) { return 0; }
int  acSystemGetFirstFreeSoundMemory(void) { return 0x80000; }
int  acSystemGetIntArray(int idx) { (void)idx; return 0; }
int  acSystemGetIntArrayLength(void) { return 0; }
int  acSystemGetIntArrayStartPtr(void) { return 0; }
/* acSystemSetStereoOrMono: real since (1163), next to the mixer above */

// ------------------------------------------------------------------
// AM (sound management)
// ------------------------------------------------------------------
int  amBankAssetTypeIs(int bank, int type) { (void)bank; (void)type; return 0; }
void amErrorSet(int e) { (void)e; }
void amIntInstallCallbackHandler(void *cb) { (void)cb; }
int  amSoundGetCallback(int snd) { (void)snd; return 0; }
int  amSoundGetPan(int snd) { (void)snd; return 64; }
int  amSoundGetSampleRate(int snd) { (void)snd; return SAMPLE_RATE; }
int  amSoundGetVoiceChannel(int snd) { (void)snd; return 0; }
int  amSoundGetVolume(int snd) { (void)snd; return 255; }
int  amSoundIsPlaying(int snd) { (void)snd; return 0; }
int  amUtilAlignNumber(int n) { return n; }
int  amUtilGetAicaVolume(void) { return 255; }
int  amUtilGetLengthInFrames(int samples) { return samples / 512; }

// ------------------------------------------------------------------
// Cache / transfer
// ------------------------------------------------------------------
void acOCBI(void *ptr) { (void)ptr; }
void acOCBWB(void *ptr) { (void)ptr; }
void acSetTransferMode(int m) { (void)m; }

// ------------------------------------------------------------------
// Public PCM decode helper (used by positional_audio.c for OpenAL)
// ------------------------------------------------------------------
int16_t *audio64_decode_adp(const char *ahf_path, int *out_samples, int *out_rate)
{
    return load_adp_from_ahf(ahf_path, out_samples, out_rate);
}

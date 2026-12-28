/* music.c -- siehe music.h. */

#include <stdio.h>
#include "vfs.h"
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <sys/stat.h>

#include "music.h"
#include "paths.h"
#include "adx.h"
#include "audio64.h"
#include "dc_rng.h"
#include "video_mode.h"
#include "music_fade.h"
#include <math.h>

#define MUSIC_NAME_MAX 64

static struct {
    char       name[MUSIC_NAME_MAX];
    char       queued[MUSIC_NAME_MAX];
    char       path[1024];
    uint8_t   *file;
    long       file_size;
    AdxStream  st;
    /* (669) RIFF/AICA-ADPCM streams (74 of the 95 files under STREAMS/,
     * among them GameOverGM): decoded at once by audio64_decode_adp_file()
     * and played from PCM, one pass -- the ADX titles loop, these do not. */
    int16_t   *pcm;
    long       pcm_frames, pcm_cursor;
    int        pcm_channels, pcm_rate;
    int        playing;
    int        last_a, last_b;
    unsigned long delivered;
} g_m;

/* ------------------------------------------------------------------ */
/* Wo die Stroeme liegen                                               */
/* ------------------------------------------------------------------ */

/* `STREAMS/` ist ein Geschwister von `AHFDATA/`, nicht darin. Statt einen
 * neuen Konfigurationsschluessel einzufuehren, wird aus jeder Archivwurzel
 * das abschliessende `AHFDATA/` abgeschnitten und `STREAMS/` angehaengt --
 * so folgt die Musik automatisch derselben Disc-Auswahl wie alles andere. */
static int stream_root(int i, char *out, size_t n)
{
    int ahf = paths_disc_dir_count();   /* (1665) Disc-Ordner aus paths.c */
    if (i < ahf) {
        const char *r = paths_disc_dir(i);
        if (!r) return 0;
        snprintf(out, n, "%sSTREAMS/", r);
        return 1;
    }
    i -= ahf;
    if (i < paths_asset_root_count()) {
        const char *r = paths_asset_root(i);
        if (!r) return 0;
        snprintf(out, n, "%s/STREAMS/", r);
        return 1;
    }
    return 0;
}

static int stream_root_count(void)
{
    return paths_disc_dir_count() + paths_asset_root_count();
}

/* Grossschreibung -- die Dateien auf der Disc sind durchgehend gross, die
 * Skriptnamen gemischt (`JackWalkGML`). Zusaetzlich wird der Originalname
 * probiert, damit ein bereits passend benanntes Verzeichnis auch traegt. */
static int find_track_file(const char *track, char *out, size_t n)
{
    if (!track || !track[0]) return 0;
    char upper[MUSIC_NAME_MAX];
    size_t k = 0;
    for (; track[k] && k < sizeof(upper) - 1; k++)
        upper[k] = (char)toupper((unsigned char)track[k]);
    upper[k] = 0;

    for (int i = 0; i < stream_root_count(); i++) {
        char root[1024];
        if (!stream_root(i, root, sizeof(root))) continue;
        const char *names[2] = { upper, track };
        for (int v = 0; v < 2; v++) {
            char p[1024];
            snprintf(p, sizeof(p), "%s%s.ADP", root, names[v]);
            struct stat sb;
            if (hh_stat(p, &sb) == 0 && S_ISREG(sb.st_mode)) {
                snprintf(out, n, "%s", p);
                return 1;
            }
            snprintf(p, sizeof(p), "%s%s.adp", root, names[v]);
            if (hh_stat(p, &sb) == 0 && S_ISREG(sb.st_mode)) {
                snprintf(out, n, "%s", p);
                return 1;
            }
        }
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* Der Abgriff des Mischers                                            */
/* ------------------------------------------------------------------ */

/* Laeuft im SDL-Audiofaden. Alles, was den Titel wechselt, geht ueber
 * a64SetMusicSource() und sperrt damit das Geraet. */
static int g_paused;   /* (1382) */
static int g_hold;     /* (1764) level music held while the alert music runs */
static void alert_reset(int armed);
static long music_pull(int16_t *out, long frames)
{
    if (!g_m.playing || g_paused || g_hold) return 0;
    if (g_m.pcm) {
        long left = g_m.pcm_frames - g_m.pcm_cursor;
        if (left <= 0) { g_m.playing = 0; return 0; }
        long n = frames < left ? frames : left;
        if (g_m.pcm_channels == 2) {
            memcpy(out, g_m.pcm + g_m.pcm_cursor * 2, (size_t)n * 2 * sizeof(int16_t));
        } else {
            for (long i = 0; i < n; i++) out[2*i] = out[2*i+1] = g_m.pcm[g_m.pcm_cursor + i];
        }
        g_m.pcm_cursor += n;
        g_m.delivered += (unsigned long)n;
        return n;
    }
    if (!g_m.file) return 0;
    long got = adx_decode(&g_m.st, out, frames, g_m.last_b != 0);   /* (1766) API[609] b = loop flag */
    if (got <= 0) { g_m.playing = 0; return 0; }
    g_m.delivered += (unsigned long)got;
    return got;
}

static void unload(void)
{
    alert_reset(0);
    a64SetMusicSource(NULL);
    g_m.playing = 0;
    free(g_m.file);
    g_m.file = NULL;
    free(g_m.pcm);
    g_m.pcm = NULL; g_m.pcm_frames = g_m.pcm_cursor = 0;
    g_m.file_size = 0;
    g_m.name[0] = 0;
    g_m.path[0] = 0;
    memset(&g_m.st, 0, sizeof(g_m.st));
}

/* ------------------------------------------------------------------ */

int music_play(const char *track, int a, int b)
{
    if (!track || !track[0]) track = g_m.queued;
    if (!track || !track[0]) {
        fprintf(stderr, "[music] kein Titel genannt und keiner vorgemerkt\n");
        return 0;
    }

    /* Derselbe Titel startet nicht neu -- FUN_8c09f010 vergleicht ebenso,
     * bevor es den Spieler zuruecksetzt. */
    if (g_m.playing && strcasecmp(g_m.name, track) == 0) {
        g_m.last_a = a; g_m.last_b = b;
        alert_reset(a);
        fprintf(stderr, "[music] '%s' laeuft bereits -- kein Neustart "
                        "(a=%d b=%d)\n", track, a, b);
        return 1;
    }

    char path[1024];
    if (!find_track_file(track, path, sizeof(path))) {
        fprintf(stderr, "[music] '%s' nicht gefunden (gesucht als "
                        "<Wurzel>/STREAMS/%s.ADP in %d Wurzeln)\n",
                track, track, stream_root_count());
        return 0;
    }

    FILE *f = hh_fopen(path, "rb");
    if (!f) { fprintf(stderr, "[music] %s nicht lesbar\n", path); return 0; }
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *buf = (uint8_t *)malloc((size_t)sz);
    if (!buf || fread(buf, 1, (size_t)sz, f) != (size_t)sz) {
        fclose(f); free(buf);
        fprintf(stderr, "[music] %s unvollstaendig gelesen\n", path);
        return 0;
    }
    fclose(f);

    AdxStream st;
    if (!adx_open(&st, buf, sz)) {
        int is_riff = (sz >= 12 && memcmp(buf, "RIFF", 4) == 0);
        free(buf);
        if (is_riff) {
            int samples = 0, rate = 0, channels = 1;
            int16_t *pcm = audio64_decode_adp_file(path, &samples, &rate, &channels);
            if (!pcm || samples <= 0) {
                fprintf(stderr, "[music] %s: RIFF, aber nicht dekodierbar\n", path);
                free(pcm);
                return 0;
            }
            unload();
            g_m.pcm = pcm;
            g_m.pcm_channels = channels == 2 ? 2 : 1;
            g_m.pcm_frames = samples / g_m.pcm_channels;
            g_m.pcm_cursor = 0;
            g_m.pcm_rate = rate;
            snprintf(g_m.name, sizeof(g_m.name), "%s", track);
            snprintf(g_m.path, sizeof(g_m.path), "%s", path);
            g_m.last_a = a; g_m.last_b = b;
            g_m.playing = 1;
            g_m.queued[0] = 0;
            a64SetMusicSource(music_pull);
            alert_reset(a);
            fprintf(stderr, "[music] '%s' -> %s : RIFF/AICA %d Hz, %d Kanaele, %ld Rahmen (%.1f s), einmalig\n",
                    g_m.name, path, rate, g_m.pcm_channels, g_m.pcm_frames,
                    rate > 0 ? (double)g_m.pcm_frames / rate : 0.0);
            return 1;
        }
        fprintf(stderr, "[music] %s ist kein brauchbares ADX\n", path);
        return 0;
    }

    unload();
    g_m.file = buf;
    g_m.file_size = sz;
    g_m.st = st;
    g_m.st.data = buf;              /* nach dem Kopieren neu binden */
    snprintf(g_m.name, sizeof(g_m.name), "%s", track);
    snprintf(g_m.path, sizeof(g_m.path), "%s", path);
    g_m.last_a = a; g_m.last_b = b;
    g_m.playing = 1;
    g_m.queued[0] = 0;
    a64SetMusicSource(music_pull);
    alert_reset(a);

    /* Der Port rechnet die Abtastrate NICHT um. Auf diesem Rechner oeffnet
     * SDL mit 44100, genau wie die Titel -- aber das Geraet wird mit
     * SDL_AUDIO_ALLOW_ANY_CHANGE geoeffnet und kann anderswo abweichen. Dann
     * liefe die Musik zu schnell oder zu langsam; das gehoert gesagt, nicht
     * stillschweigend hingenommen. */
    int dev = a64GetDeviceRate();
    if (dev > 0 && dev != st.rate)
        fprintf(stderr, "[music] WARNUNG: Geraet laeuft mit %d Hz, der Titel "
                        "mit %d Hz -- die Wiedergabe ist um %.1f%% verstimmt "
                        "(dieser Port rechnet nicht um)\n",
                dev, st.rate, 100.0 * ((double)st.rate / dev - 1.0));

    fprintf(stderr, "[music] '%s' -> %s : %d Hz, %d Kanaele, %ld Abtastwerte "
                    "(%.1f s), Schleife %ld..%ld, a=%d b=%d\n",
            g_m.name, path, st.rate, st.channels, st.samples,
            (double)st.samples / (double)st.rate, st.loop_start, st.loop_end,
            a, b);
    return 1;
}

void music_queue(const char *track)
{
    if (!track) return;
    snprintf(g_m.queued, sizeof(g_m.queued), "%s", track);
    fprintf(stderr, "[music] vorgemerkt: '%s'\n", g_m.queued);
}

void music_stop(void)
{
    if (!g_m.playing && !g_m.file) return;
    fprintf(stderr, "[music] gestoppt: '%s' nach %ld von %ld Abtastwerten\n",
            g_m.name, g_m.st.cursor, g_m.st.samples);
    unload();
}

const char   *music_current(void) { return g_m.name; }
const char   *music_queued(void)  { return g_m.queued; }
int           music_is_playing(void) { return g_m.playing; }
long          music_position(void)   { return g_m.st.cursor; }
long          music_length(void)     { return g_m.st.samples; }
unsigned long music_frames_delivered(void) { return g_m.delivered; }

int music_track_count(void)
{
    /* Nur zaehlen, was wirklich da ist -- eine Zahl aus dem Dateisystem,
     * nicht aus einer Liste im Quelltext. */
    static const char *known[] = {
        "AlertModeLongGML","AlertModePercGML","AlertModeShortGML",
        "AngelasHouseGML","BankGML","BombSequenceGML","EscapeFromLabGML",
        "GreyWolfGML","JacksThemeEdit1GML","JacksThemeGML","JackWalkGML",
        "Leila1GML","Leila2GML","Leila3GML","MallEdit1GML","MallGML",
        "RadioMusicGML","SearchModeGML","ShipFlooding1GML",
        "ShipFlooding2GML","ShipFlooding3GML"
    };
    int n = 0;
    char p[1024];
    for (unsigned i = 0; i < sizeof(known)/sizeof(known[0]); i++)
        if (find_track_file(known[i], p, sizeof(p))) n++;
    return n;
}

void music_reset(void) { music_stop(); g_m.queued[0] = 0; }

void music_dump(const char *why)
{
    fprintf(stderr, "[music] %s -- laeuft=%d '%s' bei %ld/%ld, vorgemerkt='%s', "
                    "geliefert=%lu Rahmen, Mischer zog %lu, Lautstaerke=%d\n",
            why ? why : "", g_m.playing, g_m.name, g_m.st.cursor,
            g_m.st.samples, g_m.queued, g_m.delivered,
            a64MusicFramesPulled(), a64GetMusicVolume());
}

/* (1382) FUN_8c09ffd4 / FUN_8c0a007a: before a .4XM movie (FUN_8c09e904) the
 * DC pauses the playing music slot (ADXT_Pause(slot, 1) via FUN_8c02e4a8,
 * modes 1/2/5 of 0x8c24d86c), after it resumes it (FUN_8c02e4be).  The
 * port has one music stream: it holds its position while paused. */
void music_pause(int on)
{
    if (on && !g_paused && g_m.playing) fprintf(stderr, "[music] '%s' angehalten (FUN_8c09ffd4)\n", g_m.name);
    if (!on && g_paused && g_m.playing) fprintf(stderr, "[music] '%s' fortgesetzt (FUN_8c0a007a)\n", g_m.name);
    g_paused = on ? 1 : 0;
}

/* ------------------------------------------------------------------ */
/* (1764) The alert music -- FUN_8c09f72a                               */
/* ------------------------------------------------------------------ */
/* Levels that pass a = 1 to API[609] have it.  Alert level 3: the level music
 * pauses and "AlertModeLongGML" or "AlertModeShortGML" (picked at random per
 * level, FUN_8c09ef84) plays from the start.  When the level drops to 0/1:
 *   3  the title fades out over 120 ticks, the held note misc\\stringnote
 *      fades in -- tuned to the harmony the title had reached (tables
 *      0x8c15177c / 0x8c151754: ms -> cents, FUN_8c09f5d0);
 *   4  the note alone, 120 ticks;
 *   5  "AlertModePercGML" starts, the note fades over 300 ticks, then the
 *      percussion over 1020; after that the level music resumes and fades
 *      in over 60.
 * Level 2 freezes the machine and only cuts the note.
 * The loop of the note is inferred: its flag (parameter block +0x1c) is never
 * written there, but the sample is 1.3 s long and its fade-in takes longer.
 * HH_ALERT_MUSIC=0 = off, HH_ALERT_MUSIC_TRACE=1 prints the levels. */
typedef struct { uint8_t *file; AdxStream st; int on; float gain; long done; } AlertVoice;
static struct {
    int        armed, state, prev, t_note, t_main, cents, pick;
    AlertVoice v[2];                     /* 0 = title, 1 = percussion */
    int16_t   *note; long note_n; int note_rate, note_on; double note_pos;
    float      note_gain;
    float      lv_alert, lv_perc, lv_note;
} g_al = { .lv_alert = 0.5f, .lv_perc = 0.5f, .lv_note = 0.5f };   /* 0x8c09eed8 */

static const struct { int ms, cents; } k_tune_long[] = {            /* 0x8c15177c */
    {0,0},{14000,-100},{19000,-200},{21000,0},{24500,300},{27500,400},{35000,600},
    {41000,300},{48500,400},{52000,300},{55500,-100},{59000,-200},{66000,-400},
    {69500,-200},{71000,-100},{72500,-500},{75500,-200},{80000,-100},{83500,0},
    {87000,-500},{94000,-300},{99500,-400},{101000,400},{108000,200},{111000,300},
    {113000,200},{115000,0},{9999999,-200}
}, k_tune_short[] = {                                               /* 0x8c151754 */
    {0,0},{21000,-100},{30000,-200},{35500,0},{9999999,-200}
};

static long alert_pull(int16_t *out, long frames)      /* SDL audio thread */
{
    static int16_t tmp[4096 * 2];
    if (g_paused) return 0;
    if (frames > 4096) frames = 4096;
    memset(out, 0, (size_t)frames * 4);
    for (int k = 0; k < 2; k++) {
        AlertVoice *v = &g_al.v[k];
        if (!v->on || !v->file) continue;
        long got = adx_decode(&v->st, tmp, frames, 1);
        for (long i = 0; i < got * 2; i++) {
            int32_t s = out[i] + (int32_t)(tmp[i] * v->gain);
            out[i] = (int16_t)(s > 32767 ? 32767 : s < -32768 ? -32768 : s);
        }
        v->done += got;
    }
    if (g_al.note_on && g_al.note && g_al.note_n > 1) {
        int dev = a64GetDeviceRate();
        double step = (double)g_al.note_rate / (dev > 0 ? dev : 44100) * pow(2.0, g_al.cents / 1200.0);
        for (long i = 0; i < frames; i++) {
            long p = (long)g_al.note_pos;
            int32_t s = (int32_t)(g_al.note[p] * g_al.note_gain);
            for (int c = 0; c < 2; c++) {
                int32_t m = out[2*i+c] + s;
                out[2*i+c] = (int16_t)(m > 32767 ? 32767 : m < -32768 ? -32768 : m);
            }
            g_al.note_pos += step;
            while (g_al.note_pos >= g_al.note_n) g_al.note_pos -= g_al.note_n;
        }
    }
    return frames;
}

static int alert_trace(void) { static int t = -1; if (t < 0) t = getenv("HH_ALERT_MUSIC_TRACE") ? 1 : 0; return t; }

static void voice_load(AlertVoice *v, const char *track)
{
    char path[1024];
    memset(v, 0, sizeof *v);
    FILE *f = find_track_file(track, path, sizeof path) ? hh_fopen(path, "rb") : NULL;
    if (!f) { fprintf(stderr, "[music] Alarmtitel '%s' fehlt\n", track); return; }
    fseek(f, 0, SEEK_END); long sz = ftell(f); fseek(f, 0, SEEK_SET);
    uint8_t *b = sz > 0 ? malloc((size_t)sz) : NULL;
    if (!b || fread(b, 1, (size_t)sz, f) != (size_t)sz || !adx_open(&v->st, b, sz)) { free(b); b = NULL; }
    fclose(f);
    v->file = b;
}

/* stop / rewind are done with the source unhooked: the mixer thread reads */
static void alert_hook(int on) { a64SetAlertSource(on ? alert_pull : NULL); }
static void voice_set(int k, int on) { g_al.v[k].on = on; g_al.v[k].done = 0; if (g_al.v[k].file) adx_seek(&g_al.v[k].st, 0); }

static void alert_reset(int armed)                     /* FUN_8c09f010 */
{
    const char *e = getenv("HH_ALERT_MUSIC");
    alert_hook(0);
    for (int k = 0; k < 2; k++) { free(g_al.v[k].file); memset(&g_al.v[k], 0, sizeof g_al.v[k]); }
    free(g_al.note); g_al.note = NULL; g_al.note_n = 0; g_al.note_on = 0;
    g_al.state = 1; g_al.prev = 0; g_al.t_note = g_al.t_main = 0;
    g_hold = 0;
    g_al.armed = 0;
    if (!armed) return;
    (void)dc_rand_range(0, 1);                         /* drawn twice; the second counts */
    g_al.pick = dc_rand_range(0, 1);
    if (e && e[0] == '0') return;
    voice_load(&g_al.v[0], g_al.pick ? "AlertModeShortGML" : "AlertModeLongGML");
    voice_load(&g_al.v[1], "AlertModePercGML");
    for (int i = 0; i < paths_asset_root_count() + paths_disc_dir_count() && !g_al.note; i++) {
        char p[1024]; struct stat sb; int n = 0, ch = 1;
        const char *r = i < paths_asset_root_count() ? paths_asset_root(i) : paths_disc_dir(i - paths_asset_root_count());
        if (!r) continue;
        snprintf(p, sizeof p, "%s/HEADHUNTER/SAMPLES/MISC/STRINGNOTE.ADP", r);
        if (hh_stat(p, &sb) != 0) continue;
        g_al.note = audio64_decode_adp_file(p, &n, &g_al.note_rate, &ch);
        g_al.note_n = n;
        g_al.note_pos = 0;
    }
    if (!g_al.note) fprintf(stderr, "[music] misc\\\\stringnote fehlt\n");
    g_al.armed = g_al.v[0].file != NULL;
    if (g_al.armed) alert_hook(1);
}

void music_alert_set_levels(float alert, float perc, float note)
{
    g_al.lv_alert = alert; g_al.lv_perc = perc; g_al.lv_note = note;
}

static int alert_tune(void)                            /* FUN_8c09f5d0 */
{
    int dev = a64GetDeviceRate(), c = 0;
    long ms = (long)(g_al.v[0].done * 1000.0 / (dev > 0 ? dev : 44100));
    int n = g_al.pick ? (int)(sizeof k_tune_short / sizeof k_tune_short[0]) : (int)(sizeof k_tune_long / sizeof k_tune_long[0]);
    for (int i = 0; i < n; i++) {
        int t = g_al.pick ? k_tune_short[i].ms : k_tune_long[i].ms;
        if (t > ms) break;
        c = g_al.pick ? k_tune_short[i].cents : k_tune_long[i].cents;
    }
    return c;
}

/* (1966) FUN_8c09f72a: every length is trunc(0.5 + n * G).  HH_ALERT_G_OLD=1 = alt. */
static int alert_t(int n)
{
    static int old = -1;
    if (old < 0) { const char *e = getenv("HH_ALERT_G_OLD"); old = e && e[0] == '1'; }
    return old ? n : video_ticks((float)n);
}

static void alert_step(int level)
{
    const float m = music_fade_master();
    const float title = g_al.lv_alert * m * (1.0f - music_fade_duck(1));
    const float perc  = g_al.lv_perc  * m * (1.0f - music_fade_duck(2));
    const float note  = g_al.lv_note  * m;
    const int   was   = g_al.state;

    if (level == 3) {
        if (g_al.prev == 3) g_al.note_on = 0;
        else if (g_al.state != 2 && g_al.state != 4) {
            alert_hook(0);
            g_hold = 1;
            voice_set(1, 0);
            voice_set(0, 1);
            g_al.v[0].gain = title;
            g_al.state = 2;
            alert_hook(1);
        }
        g_al.t_main = 0;
    } else if (level > 1) {
        g_al.note_on = 0;
    } else switch (g_al.state) {
    case 1: g_al.note_on = 0; break;
    case 2:
        g_al.state = 3;
        g_al.t_main = g_al.t_note = alert_t(120);
        g_al.cents = alert_tune();
        g_al.note_gain = 0; g_al.note_pos = 0; g_al.note_on = 1;
        break;
    case 3:
        g_al.note_gain = note * (1.0f - g_al.t_note / (float)alert_t(120));
        if (g_al.t_note > 0) g_al.t_note--;
        if (g_al.t_main < 1) { alert_hook(0); voice_set(0, 0); alert_hook(1); g_al.state = 4; g_al.t_main = alert_t(120); }
        else { g_al.v[0].gain = title * g_al.t_main / (float)alert_t(120); g_al.t_main--; }
        break;
    case 4:
        g_al.note_gain = note;
        if (g_al.t_main-- < 1) {
            alert_hook(0); voice_set(1, 1); g_al.v[1].gain = perc; alert_hook(1);
            g_al.state = 5; g_al.t_note = alert_t(300); g_al.t_main = alert_t(1020);
        }
        break;
    case 5:
        if (g_al.t_note > 0) {
            g_al.note_gain = note * g_al.t_note / (float)alert_t(300);
            g_al.v[1].gain = perc;
            g_al.t_note--;
        } else if (g_al.t_main > 0) {
            g_al.note_on = 0;
            g_al.v[1].gain = perc * g_al.t_main / (float)alert_t(1020);
            g_al.t_main--;
        } else {
            alert_hook(0); voice_set(1, 0); alert_hook(1);
            g_al.state = 1;
            if (g_m.queued[0]) {                       /* DAT_8c151750 */
                music_play(NULL, g_m.last_a, g_m.last_b);
                return;
            }
            float target = music_fade_channel(1);
            music_fade_to(1, 0.0f, 0);
            music_fade_to(1, target, alert_t(60));
            a64SetMusicVolume(music_fade_volume255());
            g_hold = 0;
        }
        break;
    }
    g_al.prev = level;
    if (g_al.state != was || (alert_trace() && g_al.state > 1 && (g_al.state == 5 && g_al.t_note > 0 ? g_al.t_note : g_al.t_main) % 60 == 0 && level < 2))
        fprintf(stderr, "[music] Alarmmusik Zustand %d (Stufe %d, %s, %ld Rahmen, Halteton %+d Cent): Titel %.2f Schlagzeug %.2f Halteton %.2f\n",
                g_al.state, level, g_al.pick ? "Short" : "Long", g_al.v[0].done, g_al.cents,
                g_al.v[0].on ? g_al.v[0].gain : 0.0, g_al.v[1].on ? g_al.v[1].gain : 0.0, g_al.note_on ? g_al.note_gain : 0.0);
}

void music_alert_tick(int steps, int alert_level)
{
    static int from = -1, to, tick;                    /* HH_ALERT_MUSIC_TEST=<from>:<to>: level 3 in that window */
    if (from < 0) {
        const char *t = getenv("HH_ALERT_MUSIC_TEST");
        from = 0; to = 0;
        if (t) sscanf(t, "%d:%d", &from, &to);
    }
    tick += steps;
    if (tick >= from && tick < to) alert_level = 3;
    static int shown = -1;
    if (alert_trace() && alert_level != shown)
        fprintf(stderr, "[music] Alarmstufe %d (Takt %d, scharf=%d)\n", shown = alert_level, tick, g_al.armed);
    if (!g_al.armed || g_paused) return;
    for (int i = 0; i < steps && g_al.armed; i++) alert_step(alert_level);
}

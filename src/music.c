/* music.c -- siehe music.h. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <sys/stat.h>

#include "music.h"
#include "paths.h"
#include "adx.h"
#include "audio64.h"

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
    int ahf = paths_ahf_root_count();
    if (i < ahf) {
        const char *r = paths_ahf_root(i);
        if (!r) return 0;
        size_t len = strlen(r);
        /* abschliessendes Trennzeichen weg, dann den letzten Bestandteil */
        char buf[1024];
        snprintf(buf, sizeof(buf), "%s", r);
        while (len && (buf[len-1] == '/' || buf[len-1] == '\\')) buf[--len] = 0;
        char *slash = strrchr(buf, '/');
        if (!slash) slash = strrchr(buf, '\\');
        if (slash) *slash = 0; else buf[0] = 0;
        snprintf(out, n, "%s/STREAMS/", buf[0] ? buf : ".");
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
    return paths_ahf_root_count() + paths_asset_root_count();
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
            if (stat(p, &sb) == 0 && S_ISREG(sb.st_mode)) {
                snprintf(out, n, "%s", p);
                return 1;
            }
            snprintf(p, sizeof(p), "%s%s.adp", root, names[v]);
            if (stat(p, &sb) == 0 && S_ISREG(sb.st_mode)) {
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
static long music_pull(int16_t *out, long frames)
{
    if (!g_m.playing || g_paused) return 0;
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
    long got = adx_decode(&g_m.st, out, frames, 1);
    if (got <= 0) { g_m.playing = 0; return 0; }
    g_m.delivered += (unsigned long)got;
    return got;
}

static void unload(void)
{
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

    FILE *f = fopen(path, "rb");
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

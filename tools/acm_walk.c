/* acm_walk -- laeuft mit `src/acm_loader.c` ueber alle `.ACM` und meldet, wie
 * vollstaendig der Abschnittsstrom durchkommt.
 *
 * Dieselbe Vollstaendigkeitsfrage wie `aob_walk` (404), `--act` (435) und
 * `aoa_walk` (436..439): der Lauf muss auf `CTEN` enden und danach darf nichts
 * Ungelesenes uebrig bleiben. Anders als dort gibt es hier keinen
 * Resync-Zweig -- der echte Lader bricht bei einer unbekannten Marke hart ab
 * ("Invalid chunk in \"CutScene\" file"), also tut dieser hier dasselbe.
 *
 *   ./acm_walk <verzeichnis> [--all] [--dump <datei>]
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <dirent.h>
#include <sys/stat.h>

#include "../src/acm_loader.h"

static int g_all, g_files, g_ok, g_fail, g_tail, g_mismatch;
static long long g_bytes, g_read;
static int g_tracks[10], g_keys[10];
static const char *g_dump;

static void report(const char *p, AcmScene *s)
{
    printf("== %s\n", p);
    printf("   Raum '%s%s'  Unterversion %u  Spuren %d (eroeffnet %d, beendet %d)  "
           "%u Bilder @ %u fps = %.1f s  extra %u/%u\n",
           s->room_dir ? s->room_dir : "", s->room_name ? s->room_name : "",
           s->sub_version, s->track_count, s->tracks_open, s->tracks_ended,
           s->length_frames, s->authored_fps, acm_duration_seconds(s),
           s->extra1, s->extra2);
    for (int i = 0; i < s->tracks_open; i++) {
        AcmTrack *t = &s->tracks[i];
        printf("   [%d] %-4s", i, acm_kind_name(t->kind));
        if (t->kind == ACM_CTCH)
            printf(" '%s' Typ %u -> '%s%s'", t->label ? t->label : "",
                   t->f[0], t->cat ? t->cat : "", t->name ? t->name : "");
        else if (t->kind == ACM_CTST && t->cat)
            printf(" Ton '%s'", t->cat);
        printf("  %d Schluesselbilder\n", t->key_count);
        for (int j = 0; j < t->key_count; j++) {
            AcmKey *k = &t->keys[j];
            printf("        %-4s t=%-6u", acm_kind_name(k->kind), k->f[0]);
            if (k->has_pos) printf(" pos=(%.1f %.1f %.1f)", k->pos[0], k->pos[1], k->pos[2]);
            for (int q = 0; q < k->n_s; q++)
                printf(" s%d='%s'", q, k->s[q] ? k->s[q] : "");
            printf("\n");
        }
    }
}

static void walk(const char *dir)
{
    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.') continue;
        char p[512];
        snprintf(p, sizeof(p), "%s/%s", dir, e->d_name);
        struct stat st;
        if (stat(p, &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) { walk(p); continue; }
        const char *dot = strrchr(e->d_name, '.');
        if (!dot || strcasecmp(dot, ".ACM")) continue;

        g_files++;
        AcmScene s;
        int rc = acm_load(p, &s);
        if (rc != 0) {
            g_fail++;
            printf("FEHLER %-52s %s\n", p, acm_error());
            continue;
        }
        g_ok++;
        g_bytes += s.size;
        g_read  += s.end_off;
        if (s.size - s.end_off > 0) {
            g_tail++;
            printf("REST   %-52s %d von %d Byte hinter CTEN\n", p, s.size - s.end_off, s.size);
        }
        if (s.tracks_open != s.track_count || s.tracks_ended != s.tracks_open) {
            g_mismatch++;
            printf("SPUREN %-52s AMCT sagt %d, eroeffnet %d, beendet %d\n",
                   p, s.track_count, s.tracks_open, s.tracks_ended);
        }
        for (int i = 0; i < s.tracks_open; i++) {
            g_tracks[s.tracks[i].kind]++;
            for (int j = 0; j < s.tracks[i].key_count; j++)
                g_keys[s.tracks[i].keys[j].kind]++;
        }
        if (g_all || (g_dump && strstr(p, g_dump))) report(p, &s);
        acm_free(&s);
    }
    closedir(d);
}

int main(int argc, char **argv)
{
    if (argc < 2) { fprintf(stderr, "acm_walk <verzeichnis> [--all] [--dump <teilpfad>]\n"); return 1; }
    for (int i = 2; i < argc; i++) {
        if (!strcmp(argv[i], "--all")) g_all = 1;
        else if (!strcmp(argv[i], "--dump") && i + 1 < argc) g_dump = argv[++i];
        else { fprintf(stderr, "unbekannte Option: %s\n", argv[i]); return 1; }
    }
    walk(argv[1]);
    printf("\n.ACM-Dateien gefunden %d\n", g_files);
    printf("  gelesen             %d\n", g_ok);
    printf("  abgebrochen         %d\n", g_fail);
    printf("  Rest hinter CTEN    %d\n", g_tail);
    printf("  Spurzahl abweichend %d\n", g_mismatch);
    printf("  Byte gelesen        %lld von %lld (%.3f %%)\n", g_read, g_bytes,
           g_bytes ? 100.0 * (double)g_read / (double)g_bytes : 0.0);
    printf("  Spuren   CTCH %d  CTCA %d  CTST %d  CTFX %d  CTRT %d\n",
           g_tracks[ACM_CTCH], g_tracks[ACM_CTCA], g_tracks[ACM_CTST],
           g_tracks[ACM_CTFX], g_tracks[ACM_CTRT]);
    printf("  Bilder   CHCK %d  CACK %d  STCK %d  FXFK %d\n",
           g_keys[ACM_CHCK], g_keys[ACM_CACK], g_keys[ACM_STCK], g_keys[ACM_FXFK]);
    return 0;
}

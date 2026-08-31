/* (465) adp_walk -- laeuft mit DEM ECHTEN Dekoder ueber alle `.ADP`-Stroeme
 * eines Verzeichnisses und meldet Kanalzahl, Rate, Dauer und -- bei zwei
 * Kanaelen -- Pegel und Korrelation der beiden Kanaele.
 *
 * Warum nicht in Python nachgebaut: (464) hat die Verschraenkung mit einem
 * Nachbau entschieden, und ein Nachbau prueft den Nachbau. Dieses Werkzeug
 * ruft `audio64_decode_adp_file()` selbst, also genau den Weg, den das Spiel
 * geht. Die AHF-Seite von `audio64.c` wird hier nicht gebraucht und mit
 * Attrappen erfuellt.
 *
 *   ./adp_walk <verzeichnis>
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <math.h>
#include <dirent.h>
#include <sys/stat.h>
#include <stdint.h>

#include "audio64.h"

/* Attrappen: dieses Werkzeug liest aus dem Dateisystem, nie aus einem .AHF. */
int   game_ahf_find_entry(const char *p) { (void)p; return 0; }
int   game_ahf_entry_size(void)          { return 0; }
void *game_ahf_entry_data(void)          { return NULL; }

int main(int argc, char **argv)
{
    if (argc < 2) { fprintf(stderr, "adp_walk <verzeichnis>\n"); return 1; }
    DIR *d = opendir(argv[1]);
    if (!d) { fprintf(stderr, "%s nicht zu oeffnen\n", argv[1]); return 1; }

    struct dirent *e;
    int n_files = 0, n_mono = 0, n_stereo = 0, n_fail = 0, n_unbalanced = 0;
    double worst_ratio = 1.0;
    char worst[256] = "";

    while ((e = readdir(d))) {
        const char *dot = strrchr(e->d_name, '.');
        if (!dot || strcasecmp(dot, ".ADP")) continue;
        char p[1024];
        snprintf(p, sizeof(p), "%s/%s", argv[1], e->d_name);

        int n = 0, rate = 0, ch = 0;
        int16_t *pcm = audio64_decode_adp_file(p, &n, &rate, &ch);
        n_files++;
        if (!pcm || n <= 0) { n_fail++; printf("FEHLER  %s\n", e->d_name); free(pcm); continue; }

        double secs = (double)n / (double)(rate * (ch > 0 ? ch : 1));
        if (ch == 2) {
            n_stereo++;
            /* Pegel je Kanal und Korrelation -- dieselbe Probe wie (464). */
            double sl = 0, sr = 0, ml = 0, mr = 0;
            int frames = n / 2;
            for (int i = 0; i < frames; i++) { ml += pcm[2*i]; mr += pcm[2*i+1]; }
            ml /= frames; mr /= frames;
            double vl = 0, vr = 0, cv = 0;
            for (int i = 0; i < frames; i++) {
                double a = pcm[2*i] - ml, b = pcm[2*i+1] - mr;
                vl += a*a; vr += b*b; cv += a*b;
                sl += (double)pcm[2*i]*pcm[2*i]; sr += (double)pcm[2*i+1]*pcm[2*i+1];
            }
            double rms_l = sqrt(sl/frames), rms_r = sqrt(sr/frames);
            double corr = (vl > 0 && vr > 0) ? cv / sqrt(vl*vr) : 0.0;
            double ratio = (rms_r + 1.0) / (rms_l + 1.0);
            if (ratio < 0.2 || ratio > 5.0) {
                n_unbalanced++;
                if (fabs(log(ratio)) > fabs(log(worst_ratio))) {
                    worst_ratio = ratio;
                    snprintf(worst, sizeof(worst), "%s", e->d_name);
                }
            }
            printf("%-30s 2 Kan %5d Hz %7.1f s  RMS %6.0f/%6.0f  Verh %5.2f  Korr %+.3f\n",
                   e->d_name, rate, secs, rms_l, rms_r, ratio, corr);
        } else {
            n_mono++;
        }
        free(pcm);
    }
    closedir(d);
    printf("\n.ADP-Dateien %d   einkanalig %d   zweikanalig %d   nicht dekodierbar %d\n",
           n_files, n_mono, n_stereo, n_fail);
    printf("Stereodateien mit stark unausgewogenen Kanaelen (Verhaeltnis <0,2 oder >5): %d%s%s\n",
           n_unbalanced, worst[0] ? "   schlechteste: " : "", worst);
    return 0;
}

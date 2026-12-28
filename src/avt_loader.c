/* avt_loader.c -- siehe avt_loader.h fuer Herkunft und Messung. */

#include "avt_loader.h"
#include "vfs.h"
#include "ahf_manager.h"
#include "paths.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static unsigned rd16(const unsigned char *p) { return (unsigned)(p[0] | (p[1] << 8)); }
static unsigned rd32(const unsigned char *p)
{ return (unsigned)p[0] | ((unsigned)p[1] << 8) | ((unsigned)p[2] << 16) | ((unsigned)p[3] << 24); }
static float rdf(const unsigned char *p)
{ unsigned u = rd32(p); float f; memcpy(&f, &u, 4); return f; }

static void read_planes(const unsigned char *p, int n, AvtPlane *out)
{
    int i;
    for (i = 0; i < n; i++, p += 20) {
        out[i].normal[0] = rdf(p);
        out[i].normal[1] = rdf(p + 4);
        out[i].normal[2] = rdf(p + 8);
        out[i].d         = rdf(p + 12);
        out[i].tail      = rd32(p + 16);
    }
}

int avt_parse(const unsigned char *data, int size, AvtFile *out)
{
    int off = 0, i;

    if (!data || !out || size < 2) return 0;
    memset(out, 0, sizeof(*out));

    out->plane_count = (int)rd16(data); off += 2;
    if (off + out->plane_count * 20 > size) return 0;
    if (out->plane_count > 0) {
        out->planes = (AvtPlane *)calloc((size_t)out->plane_count, sizeof(AvtPlane));
        if (!out->planes) return 0;
        read_planes(data + off, out->plane_count, out->planes);
    }
    off += out->plane_count * 20;

    if (off + 2 > size) return 0;
    out->group_count = (int)rd16(data + off); off += 2;
    if (out->group_count > 0) {
        out->groups = (AvtGroup *)calloc((size_t)out->group_count, sizeof(AvtGroup));
        if (!out->groups) { avt_free(out); return 0; }
    }

    for (i = 0; i < out->group_count; i++) {
        AvtGroup *g = &out->groups[i];
        int n;
        if (off + 4 > size) { avt_free(out); return 0; }
        /* Lesereihenfolge des DC: erst die zwei Bytes, dann die Anzahl --
         * und beide Bytes werden nach dem Lesen NEGIERT. */
        g->a = -(int)(signed char)data[off + 0];
        g->b = -(int)(signed char)data[off + 1];
        n    = (int)rd16(data + off + 2);
        off += 4;
        if (off + n * 20 > size) { avt_free(out); return 0; }
        g->count = n;
        if (n > 0) {
            g->planes = (AvtPlane *)calloc((size_t)n, sizeof(AvtPlane));
            if (!g->planes) { avt_free(out); return 0; }
            read_planes(data + off, n, g->planes);
        }
        off += n * 20;
    }

    out->bytes_used = off;
    return 1;
}

int avt_load(const char *path, AvtFile *out)
{
    if (!path || !out) return 0;
    if (!game_ahf_find_entry(path)) return 0;
    {
        int size = game_ahf_entry_size();
        const unsigned char *data = (const unsigned char *)game_ahf_entry_data();
        if (!data || size <= 0) return 0;
        return avt_parse(data, size, out);
    }
}

void avt_free(AvtFile *f)
{
    int i;
    if (!f) return;
    if (f->groups) {
        for (i = 0; i < f->group_count; i++) free(f->groups[i].planes);
        free(f->groups);
    }
    free(f->planes);
    memset(f, 0, sizeof(*f));
}

static int count_unit(const AvtPlane *p, int n, int *total)
{
    int i, ok = 0;
    for (i = 0; i < n; i++) {
        float l = sqrtf(p[i].normal[0]*p[i].normal[0] +
                        p[i].normal[1]*p[i].normal[1] +
                        p[i].normal[2]*p[i].normal[2]);
        if (fabsf(l - 1.0f) < 1e-3f) ok++;
        (*total)++;
    }
    return ok;
}

int avt_unit_normal_count(const AvtFile *f, int *total)
{
    int i, ok = 0, t = 0;
    if (!f) { if (total) *total = 0; return 0; }
    ok += count_unit(f->planes, f->plane_count, &t);
    for (i = 0; i < f->group_count; i++)
        ok += count_unit(f->groups[i].planes, f->groups[i].count, &t);
    if (total) *total = t;
    return ok;
}

/* ------------------------------------------------------------------ */

static AvtFile g_level;
static int     g_level_on;

void avt_level_set(AvtFile *f)
{
    if (g_level_on) avt_free(&g_level);
    g_level_on = 0;
    if (f && f->plane_count > 0) { g_level = *f; g_level_on = 1; }
}

static float plane_dist(const AvtPlane *q, const float p[3])
{
    return q->normal[0] * p[0] + q->normal[1] * p[1] + q->normal[2] * p[2] + q->d;
}

float avt_occlusion(const float p[3], int *group)
{
    static int off = -1;                                   /* HH_AVT_SHADE=0 = alt: the sun everywhere */
    if (off < 0) { const char *e = getenv("HH_AVT_SHADE"); off = e && e[0] == '0'; }
    if (group) *group = -1;
    if (off || !g_level_on) return 1.0f;
    int c = 0;
    for (int guard = 0; guard <= g_level.plane_count; guard++) {
        const AvtPlane *n = &g_level.planes[c];
        c = plane_dist(n, p) < 0.0f ? (short)(n->tail >> 16) : (short)(n->tail & 0xffffu);
        if (c <= 0) break;
        if (c >= g_level.plane_count) return 1.0f;
    }
    if (c >= 0 || -1 - c >= g_level.group_count) return 1.0f;
    const AvtGroup *g = &g_level.groups[-1 - c];
    float f = 1.0f;
    for (int i = 0; i < g->count; i += 2) {
        float e, d = fabsf(plane_dist(&g->planes[i], p));
        memcpy(&e, &g->planes[i].tail, sizeof e);
        if (e > d) f *= d / e;
    }
    if (group) *group = -1 - c;
    return 1.0f - f * 0.01f * (float)g->a;
}

static int g_avt_fail;
static void chk(int ok, const char *what)
{ if (!ok) { g_avt_fail++; fprintf(stderr, "[avt-test] ABWEICHUNG: %s\n", what); } }

/* Der Selbsttest liest die fuenf Dateien aus dem entpackten Baum, nicht aus
 * dem Archiv -- er soll ALLE fuenf sehen, nicht nur die des laufenden. */
static const char *g_avt_files[] = {
    "BEACHAREA/SHADOWVOLUMES/BEACHAREA.AVT",
    "FACTORYAREA/SHADOWVOLUMES/FACTORYAREA.AVT",
    "S22_GS/SHADOWVOLUMES/GASSTATION.AVT",
    "S27_HQ_1/SHADOWVOLUMES/E2_HQ1.AVT",
    "S37_39_MALL_SHOP/SHADOWVOLUMES/MALL_SHOP.AVT",
};
#define AVT_FILE_COUNT ((int)(sizeof(g_avt_files) / sizeof(g_avt_files[0])))

static unsigned char *slurp(const char *rel, int *size_out)
{
    int r;
    for (r = 0; r < paths_asset_root_count(); r++) {
        char full[512];
        FILE *fp;
        snprintf(full, sizeof(full), "%s/%s", paths_asset_root(r), rel);
        fp = hh_fopen(full, "rb");
        if (!fp) continue;
        fseek(fp, 0, SEEK_END);
        long n = ftell(fp);
        fseek(fp, 0, SEEK_SET);
        if (n <= 0 || n > (1 << 22)) { fclose(fp); continue; }
        unsigned char *buf = (unsigned char *)malloc((size_t)n);
        if (!buf) { fclose(fp); continue; }
        if (fread(buf, 1, (size_t)n, fp) != (size_t)n) { free(buf); fclose(fp); continue; }
        fclose(fp);
        *size_out = (int)n;
        return buf;
    }
    return NULL;
}

void avt_selftest(void)
{
    int i, found = 0, zero_rest = 0, unit_ok = 0, unit_total = 0;
    int sub_float = 0, sub_total = 0, top_denorm = 0, top_total = 0;

    if (!getenv("HH_AVT_TEST")) return;
    g_avt_fail = 0;

    for (i = 0; i < AVT_FILE_COUNT; i++) {
        int size = 0, j, subs = 0, t = 0, u;
        unsigned char *buf = slurp(g_avt_files[i], &size);
        AvtFile f;
        if (!buf) {
            fprintf(stderr, "[avt-test] %s: nicht gefunden\n", g_avt_files[i]);
            continue;
        }
        found++;
        if (!avt_parse(buf, size, &f)) {
            fprintf(stderr, "[avt-test] %s: PARSE FEHLGESCHLAGEN\n", g_avt_files[i]);
            g_avt_fail++;
            free(buf);
            continue;
        }
        for (j = 0; j < f.group_count; j++) subs += f.groups[j].count;
        if (f.bytes_used == size) zero_rest++;
        u = avt_unit_normal_count(&f, &t);
        unit_ok += u; unit_total += t;

        /* Das letzte Feld: im Kopf-Array denormal/NaN, in den Untersaetzen
         * ein echter float. Genau das trennt die zwei Ebenen. */
        for (j = 0; j < f.plane_count; j++) {
            float v; unsigned u32 = f.planes[j].tail;
            memcpy(&v, &u32, 4);
            top_total++;
            if (!(v == 0.0f || fabsf(v) >= 1.17549435e-38f) || v != v) top_denorm++;
        }
        for (j = 0; j < f.group_count; j++) {
            int k;
            for (k = 0; k < f.groups[j].count; k++) {
                float v; unsigned u32 = f.groups[j].planes[k].tail;
                memcpy(&v, &u32, 4);
                sub_total++;
                if ((v == 0.0f || fabsf(v) >= 1.17549435e-38f) && v == v) sub_float++;
            }
        }

        fprintf(stderr, "[avt-test] %-24s %6d B  Ebenen=%3d Gruppen=%2d Untersaetze=%3d  "
                        "Rest=%d\n",
                strrchr(g_avt_files[i], '/') + 1, size, f.plane_count,
                f.group_count, subs, size - f.bytes_used);
        avt_free(&f);
        free(buf);
    }

    fprintf(stderr, "[avt-test] %d/%d Dateien gefunden, %d davon ohne Restbytes\n",
            found, AVT_FILE_COUNT, zero_rest);
    chk(found == AVT_FILE_COUNT, "alle fuenf .AVT gefunden");
    chk(found > 0 && zero_rest == found, "jede Datei geht ohne Rest auf");

    fprintf(stderr, "[avt-test] Einheitsnormale: %d/%d\n", unit_ok, unit_total);
    chk(unit_total > 0 && unit_ok == unit_total, "jede Normale hat Laenge 1");

    fprintf(stderr, "[avt-test] letztes Feld: Untersaetze %d/%d als float lesbar, "
                    "Kopf-Array %d/%d denormal oder NaN\n",
            sub_float, sub_total, top_denorm, top_total);
    chk(sub_total > 0 && sub_float == sub_total,
        "Untersatz-Endfeld ist durchweg ein float");
    chk(top_total > 0 && top_denorm * 2 > top_total,
        "Kopf-Endfeld ist ueberwiegend KEIN float");

    /* Kontrollfall fuer den Parser: eine um ein Byte gekuerzte Datei darf
     * nicht sauber aufgehen. */
    {
        int size = 0;
        unsigned char *buf = slurp(g_avt_files[0], &size);
        AvtFile f;
        if (buf && size > 1) {
            int r = avt_parse(buf, size - 1, &f);
            fprintf(stderr, "[avt-test] Kontrolle: ein Byte gekuerzt -> parse=%d"
                            " (Rest waere %d)\n", r, r ? size - 1 - f.bytes_used : -1);
            chk(r == 0 || f.bytes_used != size - 1, "gekuerzte Datei geht nicht auf");
            if (r) avt_free(&f);
        }
        free(buf);
    }

    /* Der Archivweg -- `avt_parse()` allein misst nur den Parser. Wenn das
     * laufende Archiv ein `.AVT` fuehrt, wird auch `avt_load()` gefahren. */
    {
        int n = game_ahf_entry_count(), k, hit = 0;
        for (k = 0; k < n; k++) {
            const char *e = game_ahf_entry_path(k);
            size_t L = e ? strlen(e) : 0;
            if (L < 4 || strcasecmp(e + L - 4, ".AVT") != 0) continue;
            AvtFile f;
            if (avt_load(e, &f)) {
                int t = 0, u = avt_unit_normal_count(&f, &t);
                fprintf(stderr, "[avt-test] aus dem Archiv: '%s' -> %d Ebenen, "
                                "%d Gruppen, %d/%d Einheitsnormalen\n",
                        e, f.plane_count, f.group_count, u, t);
                chk(f.plane_count > 0 && u == t, "Archivweg liefert dasselbe");
                avt_free(&f);
                hit = 1;
            } else {
                fprintf(stderr, "[avt-test] aus dem Archiv: '%s' NICHT lesbar\n", e);
                g_avt_fail++;
            }
            break;
        }
        if (!hit)
            fprintf(stderr, "[avt-test] laufendes Archiv fuehrt kein .AVT -- "
                            "Archivweg diesmal nicht gefahren\n");
    }

    fprintf(stderr, "[avt-test] %s (%d Abweichungen)\n",
            g_avt_fail ? "FEHLER" : "in Ordnung", g_avt_fail);
}

/* .ACM-Lader -- siehe acm_loader.h fuer die Herkunft jedes Feldes. */
#include "acm_loader.h"
#include "vfs.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TAG4(a,b,c,d) ((uint32_t)(a) | ((uint32_t)(b) << 8) | \
                       ((uint32_t)(c) << 16) | ((uint32_t)(d) << 24))

/* Reihenfolge = Versandreihenfolge der ROM-Tabelle bei 0x8c133e1c. */
static const uint32_t ACM_TAGS[17] = {
    TAG4('A','M','C','T'), TAG4('C','T','C','H'), TAG4('C','H','C','K'),
    TAG4('C','H','E','N'), TAG4('C','T','E','N'), TAG4('C','T','C','A'),
    TAG4('C','A','E','N'), TAG4('C','A','C','K'), TAG4('C','T','S','T'),
    TAG4('S','T','C','K'), TAG4('C','T','F','X'), TAG4('F','X','F','K'),
    TAG4('F','X','E','N'), TAG4('S','T','E','N'), TAG4('R','T','E','N'),
    TAG4('R','T','R','K'), TAG4('C','T','R','T'),
};
static const char *ACM_TAG_NAMES[17] = {
    "AMCT","CTCH","CHCK","CHEN","CTEN","CTCA","CAEN","CACK","CTST",
    "STCK","CTFX","FXFK","FXEN","STEN","RTEN","RTRK","CTRT"
};

static char g_err[256];
const char *acm_error(void) { return g_err; }

const char *acm_kind_name(int kind)
{
    switch (kind) {
    case ACM_CTCH: return "CTCH"; case ACM_CHCK: return "CHCK";
    case ACM_CTCA: return "CTCA"; case ACM_CACK: return "CACK";
    case ACM_CTST: return "CTST"; case ACM_STCK: return "STCK";
    case ACM_CTFX: return "CTFX"; case ACM_FXFK: return "FXFK";
    case ACM_CTRT: return "CTRT"; case ACM_RTRK: return "RTRK";
    }
    return "?";
}

/* ── Lesehilfen ─────────────────────────────────────────────────────────── */

typedef struct { const uint8_t *d; int pos, size; int bad; } Rd;

static uint32_t rd_u32(Rd *r)
{
    if (r->pos + 4 > r->size) { r->bad = 1; return 0; }
    uint32_t v;
    memcpy(&v, r->d + r->pos, 4);
    r->pos += 4;
    return v;
}

static void rd_f32x3(Rd *r, float *out)
{
    if (r->pos + 12 > r->size) { r->bad = 1; return; }
    memcpy(out, r->d + r->pos, 12);
    r->pos += 12;
}

/* FUN_8c049b74: u8 Laenge, dann so viele Bytes, ohne Nullterminator. */
static char *rd_pascal(Rd *r)
{
    if (r->pos + 1 > r->size) { r->bad = 1; return NULL; }
    int n = r->d[r->pos++];
    if (r->pos + n > r->size) { r->bad = 1; return NULL; }
    char *s = (char *)malloc((size_t)n + 1);
    if (!s) { r->bad = 1; return NULL; }
    memcpy(s, r->d + r->pos, (size_t)n);
    s[n] = '\0';
    r->pos += n;
    return s;
}

/* FUN_8c049bdc: derselbe String, nur ueberlesen. */
static void rd_pascal_skip(Rd *r)
{
    if (r->pos + 1 > r->size) { r->bad = 1; return; }
    int n = r->d[r->pos++];
    if (r->pos + n > r->size) { r->bad = 1; return; }
    r->pos += n;
}

static AcmKey *track_add_key(AcmTrack *t, int kind, uint32_t sub)
{
    AcmKey *k = (AcmKey *)realloc(t->keys, (size_t)(t->key_count + 1) * sizeof(AcmKey));
    if (!k) return NULL;
    t->keys = k;
    AcmKey *nk = &t->keys[t->key_count++];
    memset(nk, 0, sizeof(*nk));
    nk->port_clip = -1;
    nk->kind = kind;
    nk->sub_version = sub;
    return nk;
}

/* ── Der Lauf ───────────────────────────────────────────────────────────── */

int acm_load(const char *path, AcmScene *out)
{
    memset(out, 0, sizeof(*out));
    FILE *f = hh_fopen(path, "rb");
    if (!f) { snprintf(g_err, sizeof(g_err), "nicht zu oeffnen"); return -1; }
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz <= 0 || sz > (1 << 24)) { fclose(f); snprintf(g_err, sizeof(g_err), "Groesse %ld", sz); return -2; }
    uint8_t *d = (uint8_t *)malloc((size_t)sz);
    if (!d || fread(d, 1, (size_t)sz, f) != (size_t)sz) {
        free(d); fclose(f); snprintf(g_err, sizeof(g_err), "Lesefehler"); return -3;
    }
    fclose(f);
    int rc = acm_parse(d, (int)sz, path, out);
    free(d);
    return rc;
}

int acm_parse(const uint8_t *d, int size, const char *label, AcmScene *out)
{
    g_err[0] = '\0';
    memset(out, 0, sizeof(*out));
    snprintf(out->path, sizeof(out->path), "%s", label ? label : "");
    if (!d || size <= 0) { snprintf(g_err, sizeof(g_err), "leerer Puffer"); return -2; }

    Rd r = { d, 0, size, 0 };
    out->size = size;

    /* Die "aktuelle" Spur je Familie -- genau wie das ROM, das dafuer fuenf
     * getrennte lokale Zeiger haelt (local_78/7c/80/84/88). */
    AcmTrack *cur_ch = NULL, *cur_ca = NULL, *cur_st = NULL, *cur_fx = NULL;
    int running = 1, rc = 0;

    while (running && !r.bad) {
        if (r.pos + 4 > r.size) {
            snprintf(g_err, sizeof(g_err), "Datei endet ohne CTEN bei 0x%x", r.pos);
            rc = -4;
            break;
        }
        uint32_t tag;
        memcpy(&tag, d + r.pos, 4);
        int c = 0;
        while (c < 17 && ACM_TAGS[c] != tag) c++;
        if (c == 17) {
            snprintf(g_err, sizeof(g_err), "unbekannte Marke '%.4s' bei 0x%x",
                     (const char *)(d + r.pos), r.pos);
            rc = -5;
            break;
        }
        r.pos += 4;
        uint32_t sub = rd_u32(&r);

        AcmTrack *t = NULL;
        AcmKey *k = NULL;

        switch (c) {
        case 0:  /* AMCT -- Kopf */
            out->sub_version = sub;
            out->length_frames = rd_u32(&r);
            out->authored_fps  = rd_u32(&r);
            out->room_dir  = rd_pascal(&r);
            out->room_name = rd_pascal(&r);
            out->track_count = (int)rd_u32(&r);
            if (out->track_count < 0 || out->track_count > 4096) {
                snprintf(g_err, sizeof(g_err), "Spurzahl %d", out->track_count);
                rc = -6; running = 0; break;
            }
            out->tracks = (AcmTrack *)calloc((size_t)out->track_count, sizeof(AcmTrack));
            if (!out->tracks && out->track_count) { rc = -7; running = 0; break; }
            out->extra1 = (sub >= 2) ? rd_u32(&r) : 0;
            out->extra2 = (sub >= 3) ? rd_u32(&r) : 0;
            break;

        case 1:  /* CTCH -- Figuren-/Requisitenspur */
            if (out->tracks_open >= out->track_count) {
                snprintf(g_err, sizeof(g_err), "mehr Spuren als AMCT ansagt (%d)", out->track_count);
                rc = -8; running = 0; break;
            }
            t = &out->tracks[out->tracks_open++];
            t->kind = ACM_CTCH; t->sub_version = sub; t->port_slot = -1;
            t->label = rd_pascal(&r);
            t->f[0] = rd_u32(&r);              /* Akteurstyp: 1 Spieler, 2 Gegner, 4 Requisite */
            t->f[1] = rd_u32(&r);
            t->f[2] = rd_u32(&r);
            t->f[3] = rd_u32(&r);              /* [4..6]: die 12 Byte am Stueck im ROM */
            t->f[4] = rd_u32(&r);
            t->cat  = rd_pascal(&r);
            t->name = rd_pascal(&r);
            t->f[5] = (sub >= 2) ? rd_u32(&r) : 0;
            t->n_f = 6;
            cur_ch = t;
            break;

        case 2:  /* CHCK -- Pose/Schluesselbild einer Figurenspur */
            if (!cur_ch) { snprintf(g_err, sizeof(g_err), "CHCK ohne CTCH bei 0x%x", r.pos); rc = -9; running = 0; break; }
            k = track_add_key(cur_ch, ACM_CHCK, sub);
            if (!k) { rc = -7; running = 0; break; }
            k->f[0] = rd_u32(&r);
            k->f[1] = rd_u32(&r);
            k->f[2] = rd_u32(&r);
            k->f[3] = rd_u32(&r);
            k->f[4] = rd_u32(&r);
            k->n_f = 5;
            if (k->f[2] != 0) { rd_f32x3(&r, k->pos); k->has_pos = 1; }
            if (k->f[1] != 0 || k->f[4] != 0) {
                k->s[0] = rd_pascal(&r);
                k->s[1] = rd_pascal(&r);
                k->n_s = 2;
            }
            if (k->f[4] != 0) { k->f[5] = rd_u32(&r); k->n_f = 6; }
            if (sub >= 2) {
                k->f[6] = rd_u32(&r); k->n_f = 7;
                k->s[2] = rd_pascal(&r);
                k->s[3] = rd_pascal(&r);
                k->n_s = 4;
            }
            break;

        case 5:  /* CTCA -- Kameraspur */
        case 8:  /* CTST -- Tonspur */
        case 10: /* CTFX -- Effektspur */
        case 16: /* CTRT -- die im Versandmaterial leere Spur */
            if (out->tracks_open >= out->track_count) {
                snprintf(g_err, sizeof(g_err), "mehr Spuren als AMCT ansagt (%d)", out->track_count);
                rc = -8; running = 0; break;
            }
            t = &out->tracks[out->tracks_open++];
            t->sub_version = sub; t->port_slot = -1;
            rd_pascal_skip(&r);       /* Beschriftung -- das ROM verwirft sie */
            if (c == 5)       { t->kind = ACM_CTCA; cur_ca = t; }
            else if (c == 8)  {
                t->kind = ACM_CTST; cur_st = t;
                t->f[0] = rd_u32(&r);
                t->f[1] = rd_u32(&r);
                t->n_f = 2;
                if (t->f[0] != 0) t->cat = rd_pascal(&r);   /* Tonruf */
                if (t->f[1] != 0) { t->f[2] = rd_u32(&r); t->n_f = 3; }
            }
            else if (c == 10) { t->kind = ACM_CTFX; cur_fx = t; }
            else              { t->kind = ACM_CTRT; }
            break;

        case 7:  /* CACK -- Kameraschluesselbild */
            if (!cur_ca) { snprintf(g_err, sizeof(g_err), "CACK ohne CTCA bei 0x%x", r.pos); rc = -9; running = 0; break; }
            k = track_add_key(cur_ca, ACM_CACK, sub);
            if (!k) { rc = -7; running = 0; break; }
            k->f[0] = rd_u32(&r);      /* Zeitstempel in Bildern (30 fps, siehe (440)) */
            k->f[1] = rd_u32(&r);
            k->f[2] = rd_u32(&r);
            k->f[3] = rd_u32(&r);
            k->n_f = 4;
            if (k->f[1] != 0) { k->f[4] = rd_u32(&r); k->n_f = 5; }
            if (k->f[2] != 0 || k->f[3] != 0) { k->s[0] = rd_pascal(&r); k->n_s = 1; }
            if (sub >= 2) { k->f[5] = rd_u32(&r); k->n_f = 6; }
            break;

        case 9:  /* STCK -- Tonschluesselbild */
            if (!cur_st) { snprintf(g_err, sizeof(g_err), "STCK ohne CTST bei 0x%x", r.pos); rc = -9; running = 0; break; }
            k = track_add_key(cur_st, ACM_STCK, sub);
            if (!k) { rc = -7; running = 0; break; }
            k->f[0] = rd_u32(&r);
            k->f[1] = rd_u32(&r);
            k->n_f = 2;
            break;

        case 11: /* FXFK -- Effektschluesselbild */
            if (!cur_fx) { snprintf(g_err, sizeof(g_err), "FXFK ohne CTFX bei 0x%x", r.pos); rc = -9; running = 0; break; }
            k = track_add_key(cur_fx, ACM_FXFK, sub);
            if (!k) { rc = -7; running = 0; break; }
            k->f[0] = rd_u32(&r);
            k->f[1] = rd_u32(&r);
            k->n_f = 2;
            k->s[0] = rd_pascal(&r);   /* Objektname */
            k->s[1] = rd_pascal(&r);   /* einzuschaltende Effekte, kommagetrennt */
            k->s[2] = rd_pascal(&r);   /* auszuschaltende Effekte */
            k->n_s = 3;
            break;

        case 3: case 6: case 12: case 13: case 14:  /* CHEN CAEN FXEN STEN RTEN */
            out->tracks_ended++;
            break;

        case 4:  /* CTEN -- Ende des Behaelters */
            running = 0;
            break;

        case 15: /* RTRK -- kommt in keiner der 60 Dateien vor; siehe todo (441) */
            snprintf(g_err, sizeof(g_err), "RTRK bei 0x%x -- im Versandmaterial nie belegt, "
                                           "Unterschleife nicht nachgebaut", r.pos - 8);
            rc = -10; running = 0;
            break;

        default:
            snprintf(g_err, sizeof(g_err), "Marke %s ohne Rumpf bei 0x%x", ACM_TAG_NAMES[c], r.pos);
            rc = -11; running = 0;
            break;
        }
    }

    if (r.bad && rc == 0) { snprintf(g_err, sizeof(g_err), "Datei endet mitten im Abschnitt"); rc = -12; }
    out->end_off = r.pos;
    if (rc != 0) { acm_free(out); return rc; }
    return 0;
}

float acm_duration_seconds(const AcmScene *s)
{
    if (!s) return 0.0f;
    uint32_t fps = s->authored_fps ? s->authored_fps : 30u;
    return (float)s->length_frames / (float)fps;
}

void acm_free(AcmScene *s)
{
    if (!s) return;
    free(s->room_dir);
    free(s->room_name);
    for (int i = 0; i < s->track_count; i++) {
        AcmTrack *t = &s->tracks[i];
        free(t->label); free(t->cat); free(t->name);
        for (int j = 0; j < t->key_count; j++)
            for (int q = 0; q < 4; q++) free(t->keys[j].s[q]);
        free(t->keys);
    }
    free(s->tracks);
    s->tracks = NULL;
    s->room_dir = s->room_name = NULL;
    s->track_count = 0;
}

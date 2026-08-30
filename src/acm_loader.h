#ifndef ACM_LOADER_H
#define ACM_LOADER_H
/*
 * .ACM -- der Cutscene-Sequenzer ("CutScenes\<name>.acm").
 *
 * Ground truth: `FUN_8c049c4c` (@8c049c4c), erreicht ueber `API[430]`
 * (`FUN_8c028218`). Die 17-Marken-Tabelle liegt als Zeigerfeld bei
 * `0x8c133e1c`; in Versandreihenfolge:
 *
 *   0 AMCT  1 CTCH  2 CHCK  3 CHEN  4 CTEN  5 CTCA  6 CAEN  7 CACK
 *   8 CTST  9 STCK  a CTFX  b FXFK  c FXEN  d STEN  e RTEN  f RTRK  10 CTRT
 *
 * Jeder Abschnitt ist `char[4] Marke` + `u32 Unterversion`, danach ein
 * markenabhaengiger Rumpf. Zwei Hilfsleser:
 *   `FUN_8c049b74` -- Pascal-String: `u8 laenge` + so viele Bytes, ohne
 *                     Nullterminator in der Datei.
 *   `FUN_8c049bdc` -- derselbe String, aber nur ueberlesen (die Spurbeschriftung
 *                     von CTCA/CTST/CTFX/CTRT wird verworfen).
 *
 * Wichtig, und in der frueheren Prosabeschreibung nicht enthalten: mehrere
 * Felder sind BEDINGT. In CHCK haengt die Positionsangabe an Feld [4], das
 * Ressourcenpaar an `[3] || [6]`, und die Unterversion 2 haengt drei weitere
 * Felder an. Ein Leser mit fester Satzlaenge laeuft daher aus dem Tritt.
 */
#include <stdint.h>

/* Knotenart == Feld [0] des jeweiligen Laufzeitdatensatzes im ROM. */
enum {
    ACM_CTCH = 0, ACM_CHCK = 1, ACM_CTCA = 2, ACM_CACK = 3,
    ACM_CTST = 4, ACM_STCK = 5, ACM_CTFX = 6, ACM_FXFK = 7,
    ACM_CTRT = 8, ACM_RTRK = 9
};

typedef struct {
    int      kind;          /* ACM_CHCK / ACM_CACK / ACM_STCK / ACM_FXFK */
    uint32_t sub_version;
    uint32_t f[8];          /* rohe u32-Felder in Dateireihenfolge */
    int      n_f;
    int      has_pos;
    float    pos[3];        /* CHCK: Weltposition, nur wenn f[2] != 0 */
    char    *s[4];          /* bis zu vier Pascal-Strings, NULL wenn nicht da */
    int      n_s;
} AcmKey;

typedef struct {
    int       kind;         /* ACM_CTCH / ACM_CTCA / ACM_CTST / ACM_CTFX / ACM_CTRT */
    uint32_t  sub_version;
    char     *label;        /* nur CTCH -- die anderen Spuren verwerfen ihre Beschriftung */
    uint32_t  f[6];
    int       n_f;
    char     *cat, *name;   /* CTCH: Modellverweis; CTST: Tonname in cat */
    AcmKey   *keys;
    int       key_count;
} AcmTrack;

typedef struct {
    char      path[512];
    uint32_t  sub_version;  /* der Unterversionswert des AMCT-Abschnitts */
    uint32_t  hdr_a, hdr_b;
    char     *room_dir, *room_name;
    int       track_count;  /* aus AMCT */
    uint32_t  extra1, extra2;
    AcmTrack *tracks;
    int       tracks_open;  /* wie viele Spuren wirklich eroeffnet wurden */
    int       tracks_ended; /* wie viele abgeschlossen wurden */
    int       end_off;      /* Byteversatz hinter CTEN */
    int       size;         /* Dateigroesse */
} AcmScene;

/* 0 = gelesen, negativ = Fehler. `acm_error()` nennt den letzten Grund.
 * `acm_parse` arbeitet auf einem Puffer -- so kommt der Inhalt direkt aus dem
 * AHF-Archiv, ohne Umweg ueber eine Datei. `acm_load` ist die Dateifassung. */
int         acm_parse(const uint8_t *data, int size, const char *label, AcmScene *out);
int         acm_load(const char *path, AcmScene *out);
void        acm_free(AcmScene *s);
const char *acm_error(void);
const char *acm_kind_name(int kind);

#endif

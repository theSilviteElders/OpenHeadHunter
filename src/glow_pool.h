/* glow_pool.h -- der 10-Platz-Leuchtvorrat bei 0x8C2483AC (todo.md 533).
 *
 * GRUNDWAHRHEIT. (209)-(213) haben diesen Vorrat vollstaendig
 * beschrieben, aber nie gebaut; (532) hat ihn als zweiten Schreiber
 * wiedergefunden. Er ist eine **projizierte, abstandsabgeschwaechte
 * dynamische Lightmap** -- kein Partikel und kein Schadensbereich.
 *
 * DER SATZ, 44 Byte (0x2c), zehn Plaetze:
 *
 *     +0x00 u16   aktiv
 *     +0x02 u16   Lightmap-Platz (der Rueckgabewert von API[238])
 *     +0x04 ptr   verfolgtes Objekt
 *     +0x08 vec3  Position -- je Bild aus obj[0x0c]/[0x1c]/[0x2c]
 *     +0x14 float Radius
 *     +0x18 float UV-Massstab
 *     +0x1c float Wert
 *     +0x20 u16   Dauer
 *     +0x22 u16   Zaehler
 *     +0x24 float Rate
 *     +0x28 float Beschleunigung
 *
 * `obj[0x0c]/[0x1c]/[0x2c]` ist die Translationsspalte einer 3x4-Matrix
 * bei `obj+0`. Der Marker **folgt** also seinem Objekt.
 *
 * DER ERZEUGER, `FUN_8c0959bc`, aus dem Disassemblat:
 *
 *     FUN_8c0959bc(r4 = obj,  r5 = lightmap, fr4 = radius,
 *                  fr5 = uv,  r6 = dauer,    fr6 = wert,
 *                  fr7 = rate, fr8 = beschl.)
 *
 * Er nimmt den **ersten freien** Platz; ist keiner frei, tut er
 * **nichts** -- kein Verdraengen, das elfte Leuchten faellt aus. Und er
 * setzt die Position NICHT; das macht erst der Takt.
 *
 * DER TAKT, `FUN_8c095b08`, je Bild:
 *
 *     for (i = 0; i < 10; i++) {
 *         if (!aktiv) continue;
 *         if (zaehler >= dauer) { aktiv = 0; continue; }
 *         if (obj) {
 *             position = obj[0x0c]/[0x1c]/[0x2c];
 *             wert += rate;  rate += beschl.;
 *             if (0 > wert) wert = 0;
 *         }
 *         zaehler++;
 *     }
 *
 * Zwei Einzelheiten, die nur das Disassemblat hergibt: die Abfrage auf
 * Ablauf steht **vor** der Rechnung (`>=`, also laeuft ein Platz mit
 * Dauer 3 genau drei Bilder), und Wert/Rate werden **nur mit einem
 * Objekt** fortgeschrieben -- ein Platz ohne Objekt altert bloss.
 *
 * DER RUECKSETZER, `FUN_8c0958e4`: alle zehn Plaetze auf
 * `aktiv = 0, obj = 0`, dann `_DAT_8c151438 = 0`.
 *
 * DIE VORAUSWAHL, `FUN_8c095ba8(?, obj)`: je Objekt ueber alle zehn
 * Plaetze, echter Abstand (`FUN_8c011526`), und behalten wird ein Platz,
 * wenn `platz.radius + obj[+24] > abstand` -- ein Kugelueberlappungstest.
 * Damit hat `+0x14` einen Leser. Das Debug-Global `_DAT_8c147b54` waehlt
 * dabei nur die Farbe (`0x8000ff00` gruen gegen `0x80ffffff` weiss) in
 * `_DAT_8c151434`.
 *
 * ZWEI SCHREIBER, EINE TABELLE. `API[239]` geht ueber den Erzeuger
 * (16 Korpusstellen, alle in Explosivrequisiten, alle mit denselben
 * Literalen `900, 0.00075, 15, 255, -23, +1`). `FUN_8c0e4ac6` schreibt
 * dagegen **direkt** an `platz = scheinwerferplatz`, jedes Bild neu, mit
 * Dauer 3 (todo.md 532). Deshalb gibt es hier beides: `glow_pool_add()`
 * sucht, `glow_pool_write()` schreibt an einen festen Index.
 */
#ifndef HH_GLOW_POOL_H
#define HH_GLOW_POOL_H

#define GLOW_POOL_MAX 10

typedef struct {
    int   active;      /* +0x00 */
    int   lightmap;    /* +0x02 */
    int   obj;         /* +0x04 -- objman-Griff, oder -1 */
    float pos[3];      /* +0x08..+0x10 */
    float radius;      /* +0x14 */
    float uv_scale;    /* +0x18 */
    float value;       /* +0x1c */
    int   life;        /* +0x20 */
    int   age;         /* +0x22 */
    float rate;        /* +0x24 */
    float accel;       /* +0x28 */
} GlowSlot;

/* FUN_8c0958e4. */
void glow_pool_reset(void);

/* FUN_8c0959bc. Rueckgabe: der belegte Platz, oder -1 wenn keiner frei
 * war -- der DC tut dann schlicht nichts. */
int  glow_pool_add(int obj, int lightmap, float radius, float uv_scale,
                   int life, float value, float rate, float accel);

/* Der direkte Schreibweg von FUN_8c0e4ac6 (todo.md 532): derselbe Satz,
 * aber an einen festen Index statt an den ersten freien. */
void glow_pool_write(int index, const GlowSlot *s);

/* FUN_8c095b08. */
void glow_pool_tick(void);

/* Die Position holt der Takt aus der Objektmatrix; das haengt am
 * Objektverwalter, also herausgereicht. Rueckgabe 0 = kein solches
 * Objekt, dann bleibt die Position stehen (der DC laesst sie ebenfalls
 * stehen, weil er dann gar nicht erst hineinlaeuft). */
typedef int (*GlowPosFn)(int obj, float out[3]);
void glow_pool_set_pos_fn(GlowPosFn fn);

const GlowSlot *glow_pool_slot(int i);
int  glow_pool_active_count(void);

/* FUN_8c095ba8s Vorauswahl. `out` nimmt bis zu GLOW_POOL_MAX Indizes;
 * Rueckgabe ist ihre Anzahl. */
int  glow_pool_select(const float center[3], float radius,
                      int out[GLOW_POOL_MAX]);

/* _DAT_8c147b54 / _DAT_8c151434. */
void     glow_pool_set_debug(int on);
unsigned glow_pool_color(void);
#define GLOW_COLOR_DEBUG  0x8000ff00u
#define GLOW_COLOR_NORMAL 0x80ffffffu

void glow_pool_dump(const char *why);

/* HH_GLOW_TEST=1 */
void glow_pool_selftest(void);

#endif /* HH_GLOW_POOL_H */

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
 * `aktiv = 0, obj = 0`, dann `_DAT_8c151438 = 0`. KORREKTUR (todo.md
 * 536): das ist **nicht** das Farbwort. Das Farbwort ist `_DAT_8c151434`
 * (vier Byte davor) und wird nur von `FUN_8c095ba8` gesetzt;
 * `_DAT_8c151438` ist der **Zaehler der Lightmap-Registratur** unten.
 * Der Ruecksetzer leert also beides zugleich -- Vorrat und Registratur
 * haben dieselbe Lebensdauer.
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
#define GLOW_FIXED (-2)        /* a place, not an object */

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
    int   gun;         /* (1833) port: obj slot + 1 whose muzzle it follows; the DC keeps the matrix pointer in +0x04 */
} GlowSlot;

/* FUN_8c0958e4. */
void glow_pool_reset(void);

/* FUN_8c0959bc. Rueckgabe: der belegte Platz, oder -1 wenn keiner frei
 * war -- der DC tut dann schlicht nichts. */
int  glow_pool_add(int obj, int lightmap, float radius, float uv_scale,
                   int life, float value, float rate, float accel);

/* FUN_8c095a4c (`API[240]`) -- derselbe Erzeuger, **ein** Unterschied
 * (todo.md 535): die Dauer kommt als **float in SEKUNDEN** statt als int
 * in Bildern, und er rechnet sie selbst um:
 *
 *     r2 = _DAT_8c149f5c ? 60 : 50
 *     r2 = (r2 + (r2 < 0)) >> 1          ; also 30 bzw. 25
 *     slot[+0x20] = (int)( (float)r2 * dauer_sekunden )
 *
 * Das ist Zeichen fuer Zeichen `video_tick_rate()`. Alle acht anderen
 * Felder sind identisch, bis in die Reihenfolge der Schreibvorgaenge.
 * `API[240]` ist damit **kein** anderes System, sondern dieselbe
 * Anmeldung mit bildratenunabhaengiger Lebensdauer -- und hat genau
 * deshalb null Aufrufstellen im cd1-Korpus: die Skripte nehmen die
 * Bildervariante. */
int  glow_pool_add_seconds(int obj, int lightmap, float radius, float uv_scale,
                           float life_seconds, float value, float rate,
                           float accel);

/* Der direkte Schreibweg von FUN_8c0e4ac6 (todo.md 532): derselbe Satz,
 * aber an einen festen Index statt an den ersten freien. */
void glow_pool_write(int index, const GlowSlot *s);

/* FUN_8c095b08. */
/* (1751) the producers that hand FUN_8c0959bc a place instead of an object
 * (a weapon's muzzle, ai+0x1c8 / ctx+0x1c8): the spot stays where it was lit. */
int  glow_pool_add_at(const float pos[3], int lightmap, float radius, float uv_scale,
                      int life, float value, float rate, float accel);
/* (1751) life 1, made anew every tick by the ROM: refreshes its own slot. */
int  glow_pool_keep(int obj, int lightmap, float radius, float uv_scale, float value);
int  glow_lightmap_named(const char *name);      /* look up, else load; -1 = full */
void glow_muzzle(int owner, const float pos[3], float peak, int life);   /* 0x8c067fd0..0x8c068018, 0x8c1007b6..0x8c1007fe */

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

/* ---- Die Lightmap-Registratur, FUN_8c095930 (todo.md 536) ---------
 *
 * `API[238]` (`load_lightmap`) laedt hierhin, und `API[239]`/`API[240]`
 * legen den Rueckgabewert in `+0x02` des Vorratssatzes ab. Auch der
 * Scheinwerfer benutzt sie (`_DAT_8c2d39e4 = FUN_8c095930(name)`,
 * todo.md 512).
 *
 *     if (_DAT_8c151438 >= 32) return 0;          ; VOLL
 *     strcpy(puffer, name);                        ; FUN_8c1247d4
 *     i = _DAT_8c151438;
 *     *(u16 *)(0x8c248564 + i*16)      = 0x54;     ; der Typ-Tag
 *     *(u16 *)(0x8c248564 + i*16 + 12) = FUN_8c0c292c("LightMaps\\", puffer);
 *     _DAT_8c151438 = i + 1;
 *     return i;
 *
 * Satz **16 Byte**, **32 Plaetze** bei `0x8c248564`, und der Zaehler ist
 * dasselbe `_DAT_8c151438`, das `FUN_8c0958e4` nullt.
 *
 * ZWEI DINGE, DIE DER DC NICHT TRENNT. Erstens gibt er bei voller Tabelle
 * **0** zurueck -- und 0 ist zugleich ein gueltiger Index. Ein Skript, das
 * als 33. laedt, bekommt stillschweigend die erste Lightmap. Zweitens
 * waechst der Zaehler nur; es gibt kein Freigeben, nur den Ruecksetzer.
 * Beides steht hier so, nicht repariert.
 *
 * `FUN_8c0c292c(praefix, name)` ist der Texturaufloeser nach Namen --
 * derselbe, den die Schriftladung benutzt. Er haengt am Archiv, also
 * reicht ihn der Aufrufer herein. */
#define GLOW_LIGHTMAP_MAX    32
#define GLOW_LIGHTMAP_TYPE   0x54     /* 84, der Typ-Tag bei +0x00 */
#define GLOW_LIGHTMAP_PREFIX "LightMaps\\"

typedef struct {
    int  type;        /* +0x00 u16 -- immer 0x54 */
    int  handle;      /* +0x0c u16 -- was der Texturaufloeser lieferte */
    char name[64];    /* nur zur Anschauung; der DC merkt ihn sich nicht */
} GlowLightmap;

/* Rueckgabe: der Platzindex. **0 heisst auch "voll"** -- siehe oben. */
int  glow_lightmap_load(const char *name);
int  glow_lightmap_count(void);
const GlowLightmap *glow_lightmap(int i);

/* `FUN_8c0c292c`. Rueckgabe: ein Texturhandle, oder 0. */
typedef int (*GlowTextureFn)(const char *full_path);
void glow_set_texture_fn(GlowTextureFn fn);

/* ---- Die Lichtrechnung, FUN_8c010e1e (todo.md 534) ----------------
 *
 * `FUN_8c095ba8` reicht `platz+0x08` als **viertes** Argument herein;
 * damit entkommt ein Zeiger auf den Satz, und `r13+12/+16/+20` sind
 * `+0x14`/`+0x18`/`+0x1c`. Der Rumpf laeuft ueber die Flaechen eines
 * Objekts (Zaehler und Ebenenliste aus dem dritten Argument) und macht je
 * Flaeche:
 *
 *     d = dot( (licht, 1), ebene )            ; vorzeichenbehafteter Abstand
 *     wenn d > 0:   wenn d > radius -> aus;  t = d / radius
 *     sonst:        wenn !(d > -200) -> aus; t = d / -200
 *     Q = licht - n*d                          ; Licht auf die Ebene projiziert
 *     alpha = wert - wert*t                    ; linear abgeschwaecht
 *     *(u8 *)(_DAT_8c151434 + 3) = (int)alpha  ; nur das A-Byte
 *     je Eckpunkt P:  (u, v) = 0.5 + uv * ( (P-Q)·U, (P-Q)·V )
 *
 * Die UV-Formel steht so nicht im Code -- der DC baut eine 4x4 in der
 * zweiten FP-Bank und laesst `ftrv xmtrx` sie anwenden. Ausmultipliziert
 * ist sie aber genau das: `fipr` liefert `dot(Q,U)*uv` und `dot(Q,V)*uv`
 * in die vierte Zeile, die dann `0.5 - x` gerechnet wird, und die ersten
 * drei Zeilen sind `U*uv` und `V*uv`. `ftrv` addiert die vierte Zeile
 * (weil die Eckpunkte als `(P, 1)` hineingehen), also
 * `0.5 + uv*dot(P,U) - uv*dot(Q,U)`.
 *
 * KORREKTUR der eigenen Notiz zu (213): dort stand „d > 0 ? Grenze
 * -200.0f : Grenze slot+0x14". Die zwei Zweige sind vertauscht --
 * `bt 0x8c010e6c` bei `d > 0` fuehrt auf den **Radius**, und -200 ist die
 * Grenze der Rueckseite. Die Substanz stimmte, die Zuordnung nicht.
 *
 * `-200` ist ein festes Rueckseitengefaelle: eine Flaeche hinter dem Licht
 * wird noch bis 200 Einheiten Tiefe beleuchtet, unabhaengig vom Radius --
 * und faellt dabei viel steiler ab als die Vorderseite (200 gegen 900).
 * Und `d == radius` faellt NICHT heraus -- geprueft wird `>`, der Rand
 * bekommt also Alpha 0. Auf der Rueckseite ist es umgekehrt: `-200` faellt
 * heraus, weil dort `!(d > -200)` prueft.
 *
 * `_DAT_8c151434` ist das Wort, dessen RGB `FUN_8c095ba8` setzt
 * (`0x80ffffff` / `0x8000ff00`) -- der Zeichner setzt RGB, diese Funktion
 * das A. Danach geht alles an `FUN_8c010744`, das PowerVR2-TA-Primitiv.
 * Dieser Port hat den Zeichenweg nicht; was hier steht, ist die Rechnung. */
#define GLOW_BACK_FALLOFF (-200.0f)   /* Literal 0x8c010f6c */
#define GLOW_UV_CENTER      0.5f      /* Literal 0x8c010f68 */

typedef struct {
    int   lit;        /* 0 = diese Flaeche bleibt dunkel */
    float t;          /* d / Grenze, in [0, 1] */
    int   alpha;      /* 0..255 -- das Byte bei _DAT_8c151434 + 3 */
    float base[3];    /* Q: das Licht auf die Flaechenebene projiziert */
} GlowProjection;

/* `plane` ist (nx, ny, nz, D) mit `d = n·P + D`. Rueckgabe = `out->lit`. */
int  glow_project(const GlowSlot *s, const float plane[4], GlowProjection *out);

/* Die Texturkoordinate eines Eckpunkts. `u_axis`/`v_axis` sind die zwei
 * Basisvektoren der Flaeche (im DC die ersten drei und die naechsten drei
 * Floats des 40-Byte-Flaechensatzes). */
void glow_project_uv(const GlowSlot *s, const GlowProjection *pr,
                     const float u_axis[3], const float v_axis[3],
                     const float p[3], float out_uv[2]);

void glow_pool_dump(const char *why);

/* HH_GLOW_TEST=1 */
void glow_pool_selftest(void);

#endif /* HH_GLOW_POOL_H */

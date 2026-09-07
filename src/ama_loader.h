/* ama_loader.h -- `.AMA`, der dritte Animationscontainer (todo.md 546).
 *
 * GRUNDWAHRHEIT: `FUN_8c0bd5f8`, der `kind == 2`-Zweig von `API[88]`
 * (`FUN_8c0228d0`), samt seiner Zehner-Kennungstabelle bei `0x8c13db54`:
 *
 *     0 AMA_   u32 Laenge; ueberspringt genau so viele Bytes,
 *              **wenn `DAT_8c149f5c == 0`** -- die 60-Hz-Flagge
 *     1 MIXS   neuer Satz (0x14 Byte), Knotenzahl aus dem Modell (`obj+6`)
 *     2 LOOP   Schleifenflagge = 1
 *     3 COMP   Komprimiertflagge = 1
 *     4 NUMN   u16, gelesen und VERWORFEN
 *     5 NODE   u16, der laufende Knoten
 *     6 NUMT   u16 Spurzahl
 *     7 NUMF   u16 Bildzahl, danach die Nutzdaten:
 *                COMP:  je Spur ein RLE-Kanal ueber `FUN_8c0bcdd0(p,1,1,f)`
 *                sonst: `numf x numt` u16, BILDWEISE verschachtelt
 *     8 MIXE   ENDE der Schleife
 *     9 EOF_   ENDE der Schleife
 *
 * `MIXE` beendet den ganzen Leser, nicht nur einen Block. Das ist der
 * Schluessel zu allem Weiteren.
 *
 * ZWEI DATEIGESTALTEN, ueber alle 49 entpackten `.AMA` gezaehlt:
 *
 *     41x  "AMA_" + u32 Laenge, ZWEI MIXS-Bloecke, dann "EOF_" + "USRN"/"USRC"
 *      8x  kein "AMA_", EIN MIXS-Block, abgeschlossen von einem einzelnen 0xFF
 *
 * UND DIE ZWEI BLOECKE SIND NICHT ZWEI KNOTEN. Sie sind **dieselbe
 * Animation in zwei Bildraten**. Beleg: in allen 41 Doppeldateien ist das
 * Verhaeltnis der beiden `NUMF` rund **1.2**, also 60/50, und in **keiner
 * einzigen** sind sie gleich -- z. B. `SEWER_RAT_WALK` 101 gegen 84.
 *
 * Damit erklaert sich der `AMA_`-Zweig: `DAT_8c149f5c` ist die 60-Hz-Flagge
 * (todo.md (533)). Ist sie 0, ueberspringt der Leser den ersten Block und
 * nimmt den zweiten -- die 50-Hz-Fassung. Ist sie gesetzt, liest er den
 * ersten, und `MIXE` beendet ihn, bevor der zweite drankaeme. **`.AMA`
 * traegt PAL und NTSC nebeneinander, und die Videoflagge waehlt aus.**
 *
 * WAS DAS KORRIGIERT. Die frueheren Notizen zu diesem Format waren aus
 * vier Ratten-Dateien von Hand gelesen, ohne den ROM-Leser:
 *
 *   1. „`AMA_` 4-byte magic" -- gilt fuer 41 von 49 Dateien. Acht haben
 *      keinen Kopf und fangen direkt mit `MIXS` an.
 *   2. „2 blocks, plausibly 2 animated nodes, e.g. body+tail" -- nein: zwei
 *      BILDRATEN. Waeren es zwei Knoten, muessten die `NUMF` gleich sein;
 *      sie sind es in keiner Datei.
 *   3. „per-track 24-byte record: 2 x u16 + 5 x float32 ... keyframe-time
 *      values" -- der Leser kennt keinen 24-Byte-Satz. Bei `COMP` ist jede
 *      Spur ein RLE-Kanal, sonst sind es `u16` je (Bild, Spur). Alle 49
 *      Dateien tragen `COMP`.
 *   4. „`COMP` has no visible payload (purpose unconfirmed)" -- `COMP` ist
 *      eine FLAGGE ohne Nutzdaten, und sie entscheidet genau die
 *      Verzweigung unter (3).
 *
 * DER RLE-KANAL ist derselbe wie `ANGL` in `.AOA` (`FUN_8c0bcdd0`):
 *
 *     u32 run_count
 *     run_count mal:
 *         u16 first, u16 last
 *         first & 0x8000 ? 4 floats (Stuetzstellen)
 *                        : (last - (first & 0x7fff) + 1) floats
 *
 * GEMESSEN: alle **49** Dateien laufen mit diesem Leser genau bis zu ihrem
 * `MIXE`, ohne eine unbekannte Kennung und ohne ueber das Dateiende zu
 * lesen.
 *
 * WAS DIE SPUREN STEUERN -- GEMESSEN, nicht geraten. Der Leser sagt es
 * nicht; der KORPUS sagt es. `.AOB` traegt einen `MIXS`-Block (Leser
 * `FUN_8c0bf1bc`, Tabelle `0x8c13dd2c`), und der traegt ein Feld, das
 * ebenfalls `NUMT` heisst. `tools/mixs_ama_link.py` haelt beide
 * gegeneinander, ueber alle 49 `.AMA` und alle 30 `.AOB` mit `MIXS`:
 *
 *     NUMT der .AMA gegen NUMT des Modells:  21 gleich, 0 verschieden
 *     22566 MELE-Untereintraege, davon Zielindex >= NUMT:  0
 *     MELE-Kopfindex < POIN-Summe des Modells:  31 von 31 Bloecken
 *                                               (meist genau POIN-1)
 *
 * Damit ist die Kette geschlossen:
 *
 *     .AOB MIXS/NUMT   = Zahl der MORPHZIELE eines Knotens
 *     .AOB MELE-Eintrag = ein betroffener VERTEX: u16 Vertexindex,
 *                         Ruhelage (3 float, der ROM verwirft sie -- POIN
 *                         hat sie schon), u16 Unterzahl, dann je Unter-
 *                         eintrag u16 ZIELINDEX < NUMT + Delta (3 float)
 *     .AMA NUMT        = dieselben Ziele
 *     .AMA Spur i      = die GEWICHTSKURVE von Ziel i ueber NUMF Bilder
 *     .AMA NODE        = welcher Knoten des Modells den Morph traegt
 *
 * `.AMA` ist also keine Skelettanimation wie `.AOA`, sondern die
 * Blendshape-Spur: Palmen und Fahnen im Wind, Schockwellen, die sich
 * aufblasen, und die zusammengesackten Koerper der Zwischensequenzen.
 * Das erklaert auch die Traegerliste -- sie ist genau die Liste der
 * `MIXS`-Traeger.
 *
 * NEBENBEFUND, der eine Doku-Vermutung ersetzt: `BMEL` ist in **5 von 30**
 * Dateien ueberhaupt belegt (`JACK*`, `ANGELA`), dort mit 8 bzw. 16
 * Eintraegen gegen `MELE`s 140+. Es sind nicht „zwei gleichberechtigte
 * Mischkanaele", sondern ein zweiter, kleiner Zielsatz an genau den
 * Figurenmodellen, zu denen es KEINE `.AMA` gibt.
 *
 * DREI `.AMA` bleiben offen: `BANDEROLL01`, `FX_LAB_SERVER`,
 * `FX_LAB_CONSOLE` -- ihr gleichnamiges Modell traegt keinen `MIXS`-Block.
 * `API[88]` sucht das Modell ueber den OBJEKTTYP, nicht ueber den
 * Dateinamen; die Namensgleichheit ist die Zuordnung dieses Werkzeugs,
 * nicht die des Spiels. Offene FRAGE, kein Widerspruch.
 *
 * WAS NICHT GEBAUT IST: die Anwendung. Dieser Port hat kein
 * typ-indiziertes Ablagefach fuer vorgeladene Klammern (siehe `API[88]`),
 * und `aob_loader.c` ueberspringt `MIXS`, statt die Deltas abzulegen --
 * ohne die Deltas gibt es nichts zu gewichten. Gebaut ist das LESEN,
 * mit der Bildratenwahl.
 */
#ifndef HH_AMA_LOADER_H
#define HH_AMA_LOADER_H

#define AMA_EXT ".AMA"

/* Ein Lauf des RLE-Kanals. `spline` = Bit 0x8000 war gesetzt. */
typedef struct {
    int    first, last;
    int    spline;
    int    value_count;
    float *values;
} AmaRun;

typedef struct {
    int     run_count;
    AmaRun *runs;
} AmaTrack;

/* Ein Knoten des Modells samt seiner Spuren.
 *
 * Der ROM legt genau das an: `MIXS` alloziert eine Zeigerreihe der
 * Groesse `objtype+6` (die Knotenzahl des MODELLS), `NODE` waehlt den
 * Platz darin, und `NUMT`/`NUMF` fuellen ihn. Ein flacher Leser mit je
 * einem `node`/`numt`/`numf` je Datei wirkt richtig, bis eine Datei
 * zwei Knoten traegt -- dann ueberschreibt der zweite den ersten
 * stillschweigend. `BEATEN_GREYWOLF_BODY.AMA` tut genau das
 * (Knoten 0 und 1, je 1 Spur x 161 Bilder); alle uebrigen 48 Dateien
 * haben einen Knoten. Ein Fall reicht. */
typedef struct {
    int       node;          /* NODE */
    int       track_count;   /* NUMT */
    int       frame_count;   /* NUMF */
    AmaTrack *tracks;        /* nur bei comp */
    unsigned short *grid;    /* nur ohne comp: frame_count * track_count */
} AmaNodeTracks;

typedef struct {
    int       loop;          /* LOOP */
    int       comp;          /* COMP */
    int       node_count;
    AmaNodeTracks *nodes;
    int       bytes_used;    /* bis einschliesslich MIXE */
    int       variant_60hz;  /* welche Fassung gelesen wurde */
    int       skipped_bytes; /* was der AMA_-Zweig uebersprungen hat */
} AmaClip;

/* Bequemlichkeit: Bildzahl des ersten Knotens, 0 wenn es keinen gibt. */
int ama_frame_count(const AmaClip *c);

/* Faltet eine Spur zu `frame_count` Werten aus, mit demselben Dekoder, den
 * `.AOA`s `ANGL` benutzt (`FUN_8c0bcdd0`, siehe `parse_angl_channel` in
 * `aoa_loader.c`): Lauf ohne Bit 0x8000 = ein Wert je Bild, Lauf mit Bit =
 * vier Koeffizienten eines kubischen Polynoms ueber `dt = bild - first`.
 * `out` muss `frame_count` Floats fassen; Bilder ohne Lauf bleiben 0.
 * Ergebnis: 1 bei Erfolg. */
int ama_track_values(const AmaNodeTracks *n, int track, float *out, int frame_count);

/* Die Spurwerte sind PROZENTE, nicht 0..1. Gemessen ueber alle 10 495 Werte
 * aller 49 Dateien: Bereich -54,0 .. 103,0, mit den Haeufungen bei genau
 * 0, 50 und 100. Die Ueberschwinger stammen aus den kubischen Laeufen. */
#define AMA_WEIGHT_SCALE 100.0f

/* `want_60hz` ist `DAT_8c149f5c`: ungleich 0 nimmt den ERSTEN Block,
 * 0 ueberspringt ihn und nimmt den zweiten. */
int  ama_parse(const unsigned char *data, int size, int want_60hz, AmaClip *out);
int  ama_load(const char *path, int want_60hz, AmaClip *out);
void ama_free(AmaClip *c);

/* HH_AMA_TEST=1 */
void ama_selftest(void);

#endif /* HH_AMA_LOADER_H */

/* adx.h -- CRI ADX, der Container der Musikstroeme.
 *
 * Die 21 Titel in `STREAMS/*.ADP` sind **kein** ADPCM im Sinne von
 * `sdk/impl/adpcm.c`, obwohl sie dieselbe Endung tragen wie die Klaenge in
 * den Archiven. Sie sind CRI ADX, und das ist aus drei Richtungen belegt:
 *
 *  1. Der Kopf: Magic `0x8000`, dahinter ein Big-Endian-Versatz auf die
 *     Daten, und unmittelbar davor die Zeichenkette **`(c)CRI`** -- bei
 *     allen 21 Dateien vorhanden.
 *  2. Das ROM nennt die Bibliothek selbst: bei `0x8c1331a0` und
 *     `0x8c1331b8` stehen die Debugtexte **`(ADXT_STAT_PLAYEND)`** und
 *     **`(ADXT_STAT_PLAYING)`** -- die Statuskonstanten von CRIs
 *     ADX-Streaming-Schicht --, und bei `0x8c133178` die Endung `'.ADP'`,
 *     die an den Titelnamen gehaengt wird.
 *  3. Die Zahl stimmt: es sind genau **21** `*GML`-Stroeme auf der Disc,
 *     und die Titeltabelle bei `FUN_8c09f1dc` hat 21 Eintraege.
 *
 * Kopf (alles Big-Endian), gemessen an allen 21 Dateien -- sie sind bis auf
 * Laenge identisch parametrisiert:
 *
 *     +0x00  u16  0x8000
 *     +0x02  u16  Datenversatz - 4        (hier immer 2044 -> Daten bei 2048)
 *     +0x04  u8   Kodierung               (3 = ADX-Standard)
 *     +0x05  u8   Blockgroesse            (18)
 *     +0x06  u8   Bits je Abtastwert      (4)
 *     +0x07  u8   Kanaele                 (2)
 *     +0x08  u32  Abtastrate              (44100)
 *     +0x0c  u32  Abtastwerte je Kanal
 *     +0x10  u16  Hochpassfrequenz        (500)
 *     +0x12  u8   Version                 (3)
 *     +0x13  u8   Flags                   (0 = unverschluesselt)
 *     +0x18  u32  Schleife an             (1)
 *     +0x1c  u32  Schleifenanfang, Abtastwert
 *     +0x20  u32  Schleifenanfang, Byte
 *     +0x24  u32  Schleifenende, Abtastwert
 *     +0x28  u32  Schleifenende, Byte
 *
 * Bei allen 21 laeuft die Schleife ueber die ganze Datei.
 *
 * Ein Block traegt je Kanal 18 Byte: ein Big-Endian-s16-Skalar, dahinter 32
 * vorzeichenbehaftete 4-Bit-Werte. Die Kanaele stehen blockweise
 * verschraenkt. Vorhersage mit zwei Ruecklaeufen; die Koeffizienten folgen
 * aus Hochpassfrequenz und Abtastrate.
 *
 * **Warum stroemend und nicht am Stueck:** `JACKSTHEMEGML` hat 12.776.352
 * Abtastwerte je Kanal -- vollstaendig dekodiert waeren das rund **51 MB**.
 * Die Datei selbst ist 12 MB. Also wird die Datei gehalten und im
 * Audiorueckruf blockweise dekodiert.
 */

#ifndef HH_ADX_H
#define HH_ADX_H

#include <stdint.h>

typedef struct {
    const uint8_t *data;        /* die ganze Datei, dem Aufrufer gehoerend */
    long           size;

    long           data_offset; /* +0x02 + 4                                */
    int            channels;
    int            rate;
    long           samples;     /* je Kanal                                 */
    int            block_size;  /* +0x05, hier immer 18                     */
    int            highpass;
    int            version;
    int            encrypted;

    int            loop_enabled;
    long           loop_start;  /* Abtastwert je Kanal                      */
    long           loop_end;

    /* Vorhersagekoeffizienten, 12-Bit-Festkomma. */
    int32_t        coef1, coef2;

    /* Laufender Zustand. */
    long           cursor;      /* naechster Abtastwert je Kanal            */
    int32_t        hist1[2], hist2[2];
} AdxStream;

/* Liest den Kopf. `data` muss die ganze Datei sein und den Aufruf
 * ueberleben. Gibt 1 zurueck, wenn es ein brauchbares ADX ist -- ein
 * verschluesseltes (Flags != 0) wird abgelehnt statt still falsch dekodiert. */
int  adx_open(AdxStream *st, const uint8_t *data, long size);

/* Setzt den Lesezeiger auf einen Abtastwert und stellt die Ruecklaeufe auf
 * Null. Genau genommen ist das ein Neuanfang, kein Sprung: ADX ist ohne die
 * Vorgeschichte nicht exakt fortsetzbar, und an einer Schleifengrenze faellt
 * das nicht auf. Ehrlicher, als eine exakte Position zu behaupten. */
void adx_seek(AdxStream *st, long sample);

/* Dekodiert bis zu `frames` verschraenkte Stereo-Rahmen nach `out`
 * (2 s16 je Rahmen, auch bei einkanaligen Dateien -- der Kanal wird dann
 * verdoppelt). Gibt die Zahl der wirklich gelieferten Rahmen zurueck; 0
 * heisst Dateiende. Mit `loop` != 0 wird an der Schleifengrenze umgesetzt
 * statt aufzuhoeren. */
long adx_decode(AdxStream *st, int16_t *out, long frames, int loop);

#endif /* HH_ADX_H */

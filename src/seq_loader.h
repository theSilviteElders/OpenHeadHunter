/* seq_loader.h -- `.SEQ`, die Klangsequenzen.
 *
 * Eine `.SEQ` ist eine kurze Liste von Schritten: je Schritt ein Samplename,
 * eine Dauer, eine Lautstaerke, eine Schleifenflagge und ein Tonhoehenversatz.
 * Das Spiel benutzt sie ueberall dort, wo ein Klang aus mehreren Teilen
 * besteht -- Leilas klingelndes Telefon, der Kontrollpunktton der
 * Motorradabschnitte (`API[514]`, siehe todo.md (378)).
 *
 * ---------------------------------------------------------------------
 * Byteformat
 * ---------------------------------------------------------------------
 * Nicht neu hergeleitet: es steht seit 2026-07-22 feldweise in
 * `docs/formats.md` ("SEQ -- Sound Sequences"), gewonnen aus dem DC-Lader
 * `FUN_8c0d4c90`. Hier nur nachgebaut.
 *
 *     uint16  entry_count
 *     uint16  loop_restart      Eintrag, bei dem eine Schleife neu ansetzt
 *     entry_count x {
 *         uint8   name_len      EINSCHLIESSLICH des abschliessenden Nullbytes
 *         char[]  sample_name   ".wav" wird abgeschnitten, falls vorhanden
 *         uint16  duration      in ZEHNTELsekunden
 *         float32 volume
 *         uint16  sample_loop   ungleich 0: das Sample laeuft den Schritt lang
 *         uint16  pitch         Tonhoehenversatz
 *     }
 *
 * Der Name ist laengenpraefigiert UND nullterminiert -- redundant, aber so
 * steht es in den Dateien.
 *
 * ---------------------------------------------------------------------
 * Was hier NICHT drin ist
 * ---------------------------------------------------------------------
 * Die Wiedergabe. Der DC hat dafuer eine Familie von rund zehn
 * Konstruktoren (`FUN_8c0d5de8` und Geschwister, je einer fuer feste
 * Position / angeheftetes Objekt / ohne Position, schleifend oder einmalig)
 * und einen 0x5c-Satz je laufender Instanz. Der **Bildtakt**, der eine
 * Sequenz weiterschaltet, ist in diesem Projekt bisher nicht gefunden
 * worden (`docs/formats.md`, Nachtrag vom 2026-07-23). Diese Datei liest
 * also nur -- wer abspielen will, baut den Takt darauf, und `duration` in
 * Zehntelsekunden ist dafuer die einzige belegte Zeitangabe. */
#ifndef HH_SEQ_LOADER_H
#define HH_SEQ_LOADER_H

#include <stdint.h>

#define SEQ_MAX_ENTRIES   64
#define SEQ_MAX_NAME      64

typedef struct {
    char     sample[SEQ_MAX_NAME];  /* ohne ".wav", ohne Nullbyte-Rest       */
    uint16_t duration;              /* Zehntelsekunden                       */
    float    volume;
    uint16_t sample_loop;
    uint16_t pitch;
} SeqEntry;

typedef struct {
    int      entry_count;
    uint16_t loop_restart;
    SeqEntry entries[SEQ_MAX_ENTRIES];
} SeqSound;

/* Aus rohen Bytes lesen. Rueckgabe: verbrauchte Byte, oder <0 bei Fehler.
 * Ein sauber gelesenes `.SEQ` verbraucht die Datei GENAU -- das ist die
 * Pruefung, mit der der Parser gegen den Korpus gemessen wird. */
int seq_parse(const uint8_t *data, int size, SeqSound *out);

/* Aus dem gemounteten Archiv laden. Der Pfad ist der Archiveintrag, also
 * z.B. `HEADHUNTER\SAMPLES\BIKE\RSCHECKB.SEQ`. 0 bei Misserfolg. */
int seq_load(const char *path, SeqSound *out);

/* Gesamtdauer in Sekunden -- die Summe der Schritte. */
float seq_total_seconds(const SeqSound *s);

#endif /* HH_SEQ_LOADER_H */

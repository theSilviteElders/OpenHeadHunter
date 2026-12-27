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

/* ---------------------------------------------------------------------
 * Wiedergabe
 * ---------------------------------------------------------------------
 * Eine Sequenz an einer Weltposition starten. Der Takt schaltet Schritt fuer
 * Schritt weiter und startet je Schritt dessen Sample ueber
 * `pos_audio_emitter_start()`.
 *
 * **Der DC-Takt ist NICHT bekannt.** Die Konstruktorfamilie (`FUN_8c0d5de8`
 * und Geschwister) ist gefunden, der Bildtakt, der eine Sequenz
 * weiterschaltet, nie (`docs/formats.md`, Nachtrag 2026-07-23). Was hier
 * laeuft, ist die einzige Lesart, die die Daten stuetzen: `duration` ist in
 * Zehntelsekunden (gemessen ueber 223 Eintraege, todo (379)), also laeuft
 * jeder Schritt so lange und danach kommt der naechste. `loop_restart` ist
 * im ganzen Korpus 0, wird also gelesen, aber nie gebraucht.
 *
 * Rueckgabe: ein GRIFF >= SEQ_HANDLE_BASE, oder -1.
 *
 * Der Griff liegt bewusst in einem eigenen Zahlenbereich, weit oberhalb jedes
 * Emittergriffs von `positional_audio.c`. Dasselbe Muster wie
 * `ASB_ENEMY_HANDLE_BASE` in `asb_api.c`, und aus demselben Grund: die Skripte
 * reichen den Griff an `API[369]`/`API[375]` weiter, und die muessen ohne
 * Rateschritt erkennen, welche Schicht gemeint ist. Ein Griff 3 waere sonst
 * mal ein Emitter und mal eine Sequenz. */
#define SEQ_HANDLE_BASE  0x40000000

int  seq_play_at(const SeqSound *s, float x, float y, float z,
                 float ref_dist, float max_dist, float gain);

/* Eine laufende Sequenz anhalten. Fremde Griffe werden ignoriert, damit der
 * Aufrufer nicht selbst unterscheiden muss. */
void seq_stop(int handle);

/* (1782) Anlegen ohne Ton (API[370]/[372]), starten (API[369]), Lautstaerke
 * (API[379]). */
int  seq_create(const SeqSound *s, float x, float y, float z,
                float ref_dist, float max_dist, float gain,
                int loop, int world, int layer);
void seq_play(int handle);
int  seq_get_volume(int handle, float *a, float *b);
void seq_set_volume(int handle, int mode, float value);

/* Eine laufende Sequenz an ein Objekt haengen. Auf der DC ist eine laufende
 * Sequenz KEIN eigener Satz: sie haengt als Zeiger auf +0x4c IM Emittersatz
 * (dort liest FUN_8c0d3798s Bildtakt sie), also gilt der Besitzerzeiger auf
 * +0x18 fuer sie genauso. Im Port hat jeder Schritt seinen eigenen Emitter,
 * darum merkt sich die Stimme den Besitzer und reicht ihn an jeden neuen
 * Schrittemitter weiter. */
void seq_attach(int handle, int obj_handle);

/* Gehoert der Griff dieser Schicht? */
static inline int seq_is_handle(int h) { return h >= SEQ_HANDLE_BASE; }

/* Ein Bild weiter. `dt` in Sekunden. */
void seq_tick(float dt);

/* Alles anhalten -- beim Levelwechsel, wie die Emitter selbst. */
void seq_reset(void);                      /* (1934) spares the level file's own */
void seq_level_clear(void);                /* before a level file is read: all */
void seq_set_level(int handle, float pitch, int start);

/* Wie viele Sequenzen gerade laufen, und wie viele seit dem Zuruecksetzen
 * gestartet wurden -- die beiden Messwerte. */
int  seq_active_count(void);
int  seq_started_count(void);

#endif /* HH_SEQ_LOADER_H */

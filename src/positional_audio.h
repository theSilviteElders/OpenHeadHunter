#ifndef HH_POSITIONAL_AUDIO_H
#define HH_POSITIONAL_AUDIO_H

/* 3D positional audio via OpenAL.
   Sources are created from ADP files found in the current AHF archive.
   SDL audio (audio64) continues to handle 2D ambient loops in parallel. */

void pos_audio_init(void);
/* (1163) options page AUDIO row: 1 = mono (also folds audio64/FMV) */
void pos_audio_set_mono(int mono);
void pos_audio_shutdown(void);

/* Update listener transform — call each frame after camera_apply().
   Forward and up vectors are passed explicitly so the caller controls orientation. */
void pos_audio_update_listener(float x,  float y,  float z,
                               float fx, float fy, float fz,
                               float ux, float uy, float uz);

/* Load and position a world-sound source.
   wsnd_name  — short dev-build hint (e.g. "Environment\COKE_Loop.wav"); the loader
                strips the dir, uppercases the stem, appends ".ADP" and searches
                the current AHF archive for a case-insensitive suffix match.
   ref_dist   — inner radius (full volume), max_dist — outer radius (silent).
   gain       — overall volume scale.
   loop       — non-zero for looping sources. */
/* (1934) one WSND entry of the level file; entry i = slot i, the number scripts use */
void pos_audio_add_level_sound(const char *name, float x, float y, float z, float ref_dist, float max_dist,
                               float gain, int cents, int layer, int loop, int start);
int  pos_audio_level_handle(int h);          /* slot -> its sequence, if it is one */
void pos_audio_add_source(const char *wsnd_name,
                           float x, float y, float z,
                           float ref_dist, float max_dist, float gain,
                           int loop);

/* ---------------------------------------------------------------------
 * Script-driven emitters (ASB API[368]/[370]/[371]/[372]/[376]/[377]).
 *
 * The DC keeps a single 0x5c-byte-stride emitter pool that all six
 * registration APIs allocate into; each returns the slot index, which the
 * script stores and later hands to API[369] (START) or API[375] (stop).
 * (1782) Corrected: this used to say "stop" and "free", and registering
 * used to play at once. See pos_audio_emitter_create()/_play().
 * These three calls are that pool's PC-side equivalent.
 *
 * `world_space` 0 reproduces the DC's non-positional emitter modes (type
 * bytes 9/10, selected when both radii are zero): the source is pinned to
 * the listener so it plays at constant volume regardless of camera.
 *
 * Returns a handle >= 0, or -1 if the sound could not be resolved/played.
 * Handles are only valid until pos_audio_clear_sources(). */
int  pos_audio_emitter_start(const char *wsnd_name,
                             float x, float y, float z,
                             float ref_dist, float max_dist, float gain,
                             int loop, int world_space);

/* (1782) API[368]/[371]: register without a sound; API[369] (FUN_8c0d4a32):
 * start it, nothing while it plays. `layer` is the script's last argument
 * (rec+0x4a), see pos_audio_set_mode(). */
int  pos_audio_emitter_create(const char *name, float x, float y, float z,
                              float ref_dist, float max_dist, float gain,
                              int loop, int world_space, int layer);
void pos_audio_emitter_play(int handle);
void pos_audio_emitter_set_layer(int handle, int layer);

/* API[375] (FUN_8c0d4b9c): stop the emitter but leave the slot claimed. */
void pos_audio_emitter_stop(int handle);
/* (777) FUN_8c0d4bdc: 1 while the emitter's source is still playing. */
int  pos_audio_emitter_playing(int handle);

/* Stop and release the slot for reuse (the port's own emitters only). */
void pos_audio_emitter_free(int handle);
/* (1348) FUN_8c0d7918(4/0): hold every playing source but `keep` while the pause menu is open. */
void pos_audio_menu_pause(int on, int keep);   /* = pos_audio_set_mode(on ? 4 : 0) */
/* (1351) FUN_8c0d7918 / FUN_8c0d7928: the sound mode; sources whose layer
 * (the mode they were started under) is below it hold. */
void pos_audio_set_mode(int mode);
int  pos_audio_get_mode(void);
int  pos_audio_snd_mode_old(void);


/* ---------------------------------------------------------------------
 * Attached emitters -- ROM ground truth, FUN_8c0d44c0 / FUN_8c0d4892.
 *
 * The DC emitter record carries an OWNER POINTER at +0x18. Two of the six
 * registration entry points take it as their first script argument:
 * API[371] (FUN_8c027718 -> FUN_8c0d44c0) and API[372] (FUN_8c027798 ->
 * FUN_8c0d4892). Neither writes a position of its own -- FUN_8c0d44c0 has
 * no store to +0x00/+0x04/+0x08 at all. The position comes from the owner,
 * every frame, in the spatialiser FUN_8c0d2a70 (reached from the per-frame
 * sound tick FUN_8c0d3798):
 *
 *     if (rec->owner) FUN_8c09aeb2(rec->owner + 8, rec);
 *
 * and FUN_8c09aeb2 copies +0xc / +0x1c / +0x2c out of `owner + 8` -- the
 * translation column of a 3x4 row-major matrix, i.e. exactly this port's
 * m[3] / m[7] / m[11]. So an attached emitter sits on its object's world
 * transform and follows it.
 *
 * The owner also picks the type byte at +0x3e, which is where the earlier
 * reading in asb_api.c was wrong: FUN_8c0d44c0 branches on `owner != 0`,
 * NOT on the two radii (that rule is FUN_8c0d4294's, i.e. API[368]/[370]).
 *
 *     owner == 0 : type 9 (one-shot) / 10 (looping)  -- non-positional
 *     owner != 0 : type 6 (one-shot) /  5 (looping)  -- 3D, attached
 *
 * The full enumeration, cross-checked against FUN_8c0d2a3a (looping test
 * = {1,5,10}) and FUN_8c0d3798's finish test ({2,6,9}):
 *
 *     1 / 2  positional, fixed coordinates   (API[368]/[370])
 *     5 / 6  positional, attached to owner   (API[371]/[372])
 *     9 / 10 non-positional                  (either, owner/radii zero)
 */

/* Move a running emitter. Also the primitive behind the attachment tick. */
void pos_audio_emitter_set_position(int handle, float x, float y, float z);
/* (701) Playback rate of an emitter (1.0 = as recorded) -- the engine
 * loops of the bike are pitched between their RPM steps. */
void pos_audio_emitter_set_pitch(int handle, float pitch);

/* Bind a running emitter to an object slot (as understood by objman_get()).
 * Pass -1 to detach. An attached emitter's coordinates are overwritten from
 * the object every tick, so the ones given at start time stop mattering. */
void pos_audio_emitter_attach(int handle, int obj_handle);

/* Ein Bild Raumklang -- der Port-Gegenpart zu FUN_8c0d2a70, in dessen
 * Reihenfolge: Besitzer nachziehen, dann fuer raeumliche Emitter die
 * Entfernungsabschaltung gegen `max_dist` und die Verdeckungsdaempfung ueber
 * zwei `.ACT`-Segmentabfragen. `HH_OCCL=0` schaltet nur die Verdeckung ab
 * (der Kontrollarm); die Nachfuehrung und die Abschaltung bleiben. */
/* (449) Ein 2D-Strom, hoerpositionsunabhaengig -- fuer den Tonruf einer
 * `.ACM`-Cutscene.
 *
 * Die Konsole hat dafuer einen EIGENEN ADX-Stromplatz: `FUN_8c02b292/210/77c`
 * verwalten vier Plaetze, und die Aufrufer legen die Rollen fest -- 0 und 1
 * Musik, 2 die Alarmpercussion (`AlertModePercGML`), **3 der Cutscene-Ruf**
 * (`FUN_8c04b310` bereitet vor, `FUN_8c04ad62` startet und stoppt). Musik und
 * Dialog laufen dort also nebeneinander. Dieser Port hat mit `music.c` nur
 * einen Stromabspieler; der Ruf laeuft deshalb hier ueber OpenAL, damit er
 * die Musik nicht verdraengt.
 *
 * `adp_path` ist ein Dateipfad, kein Archiveintrag: die Konsole ruft
 * `ADXT_StartFname`, und die Dateien liegen lose unter `STREAMS/` neben
 * `AHFDATA/`, nicht in einem `.AHF`. */
int  pos_audio_play_2d(const char *adp_path);
void pos_audio_stop_2d(int handle);
/* (1117) Stromplatz 3, Pegel und Pause.  FUN_8c02e488(3, pegel) ->
 * FUN_8c02b804 speichert den Pegel in 0x8c1f5274[3] und gibt ihn als
 * ADXT-Daempfung 20*log10(pegel) dB weiter -- linear in der Amplitude, wie
 * AL_GAIN.  Der Pegel BLEIBT bis zum naechsten Setzen; die Startfunktion
 * FUN_8c02b39e wendet den gespeicherten an.  FUN_8c02e4a8/e4be(3) = ADXT
 * Pause 1/0 (FUN_8c1591c8 ueber 0x8c02b9c0/0x8c02b9f4).  Setzer: die
 * Cutscene-Tonspur (STCK, acm_play.c), API[363], die Bankhack-Ansage.
 * Ein neuer Start hebt die Pause auf. */
void  pos_audio_2d_set_gain(float gain);
float pos_audio_2d_gain(void);
void  pos_audio_2d_pause(int on);

void pos_audio_tick(void);

/* API[386]'s global SFX level, todo.md (481). The DC keeps a {current,
 * target, rate} float triple at 0x8c270b50 and feeds `current` into
 * FUN_8c02e3c8, which scales it by 11 and hands the result to every
 * `_acDigiPlayWithParameters` call the sound module makes -- i.e. one
 * master volume for all effects, optionally faded over N frames.
 *
 * Here it lands on the OpenAL listener gain, which scales every source
 * the same way. The DC's x11 quantisation is deliberately NOT copied:
 * it is the AICA's volume resolution, not part of the meaning.
 * `frames <= 0` snaps, as it does there. */
void  pos_audio_set_sfx_level(float target, int frames);
float pos_audio_sfx_level(void);

/* Was der letzte Tick getan hat: raeumliche Emitter gesamt, davon ausser
 * Reichweite, davon voll verdeckt, davon teilgedaempft, und der kleinste
 * aufgetretene Daempfungsfaktor. */
/* Die zuletzt gesetzte Hoererposition -- die Bezugsgroesse beider
 * Rechnungen. Ein Selbsttest, der die Entfernungsabschaltung beurteilt,
 * ohne sie zu drucken, beurteilt nichts. */
const float *pos_audio_listener(void);

/* Die Abstandskurve der DC (FUN_8c0d707c), zum Nachrechnen und Vergleichen.
 * Der Port stellt OpenAL auf dieselbe Kurve ein; diese Funktion ist der
 * Beleg, nicht der Rechenweg im Betrieb. */
float pos_audio_dc_distance_gain(float ref, float max, float d, float gain);

/* Das aktive OpenAL-Abstandsmodell, aus der Bibliothek zurueckgelesen. */
int   pos_audio_distance_model(void);

void pos_audio_tick_stats(int *world, int *far_away, int *occluded,
                          int *damped, float *min_factor);

/* How many emitters are currently attached (diagnostics). */
int  pos_audio_attached_count(void);

/* Diagnose: jeden angehefteten Emitter mit Besitzerplatz und aktueller
 * Weltposition auf stderr. Der Punkt ist die Position -- vor der Anheftung
 * standen genau diese Klaenge auf (0,0,0), weil API[371]/[372] gar keine
 * Koordinaten uebergeben. */
void pos_audio_attached_dump(const char *tag);

/* Selbsttest der Nachfuehrung: den Besitzer des ersten angehefteten Emitters
 * um einen bekannten Betrag verschieben, `pos_audio_tick()` laufen lassen,
 * die Position aus OpenAL zurueckLESEN und wieder zuruecksetzen. Druckt
 * beide Werte, damit "hat nachgezogen" an Zahlen haengt und nicht daran,
 * dass die Funktion aufgerufen wurde. Gibt 1 zurueck, wenn getestet
 * wurde, 0 wenn nichts angeheftet war. */
int  pos_audio_attach_selftest(const char *tag);

/* ---------------------------------------------------------------------
 * Lautstaerke: zwei Faktoren, wie auf der DC (API[379]).
 *
 * `FUN_8c0d707c` bekommt das PRODUKT aus satz+0x24 und satz+0x28 als
 * Verstaerkung. `API[379]` (FUN_8c029124) setzt einen davon -- Modus 1 den
 * ersten (FUN_8c0d6eb4), Modus 2 den zweiten (FUN_8c0d6f98) -- entweder
 * sofort (Dauer 0) oder als Rampe ueber `steps` Bilder (FUN_8c0d7172, von
 * FUN_8c0d723e geschrittet). Werte werden auf [0,1] geklemmt; faellt das
 * Produkt auf 0, haelt der Klang an, steigt es von 0, faengt er neu an.
 * `HH_FADE=0` schaltet das Schritten ab. */
void pos_audio_set_volume(int handle, int mode, float value);
void pos_audio_volume_ramp(int handle, float target, int steps, int mode);

/* Laufende Rampen, insgesamt angelegte, und wieviele davon sofort wirkten. */
void pos_audio_ramp_stats(int *active, int *started, int *immediate);

/* Beide Faktoren eines Emitters lesen. 0, wenn der Griff nichts trifft. */
int  pos_audio_emitter_volume(int handle, float *a, float *b);

/* Selbsttest der Rampe: auf dem ersten belegten Emitter eine Blende ueber
 * `steps` Bilder auf `target` anlegen, sie Bild fuer Bild schritten und
 * jeden Zwischenwert DRUCKEN, danach den Ausgangswert wiederherstellen.
 * Notwendig, weil in einem Leerlauf ohne Spieler kein Skript des Korpus
 * eine `API[379]`-Stelle erreicht -- ohne diesen Test waere die Verdrahtung
 * unbelegt. Gibt 1 zurueck, wenn getestet wurde. */
int  pos_audio_ramp_selftest(const char *tag, float target, int steps);

/* ---------------------------------------------------------------------
 * Klanggruppen-Bitmaske -- API[380] (FUN_8c0291ba -> FUN_8c0d73e4).
 *
 * Ein einzelnes 32-Bit-Wort, `DAT_8c151d90`, in der Klangwerk-Initialisierung
 * `FUN_8c0d2814` auf 0 gesetzt. `FUN_8c0d73e4(bit, an)` setzt oder loescht
 * ein Bit, `FUN_8c0d741c(bit)` fragt es ab. Mehr Zugriffe gibt es im ganzen
 * ROM nicht.
 *
 * Der einzige Leser sitzt bei `0x8c106a38`, im Spieler-Haupttakt
 * `FUN_8c103168` (den Ghidras Autoanalyse nie als Funktion angelegt hat).
 * Aufgeloest 2026-08-26 -- Bit 0 gibt den gelegentlichen ZUSATZ-SCHRITTKLANG
 * des Spielers frei:
 *
 *     if (!FUN_8c0d741c(0)) return;          Bit aus -> nichts
 *     if (rand() % 10 >= 2) return;          2 von 10
 *     switch (rand() % 3) {
 *       case 0: FUN_8c0d6462(cache[@88])     Hock-/Aufstehbank des Materials
 *       case 1,2: FUN_8c0d6228(cache[@96])   Schleifbank
 *     }
 *
 * `cache` ist der benannte Klanggruppen-Cache `0x8c240084`; die beiden
 * Indizes stehen im Rahmen des Haupttakts und werden dort einmal je Material
 * gesetzt (siehe docs/formats.md, "The named sound-group cache"). Der Korpus
 * passt: von vier Aufrufstellen -- alle in `S27_HQ_1.ASB` -- ist die einzige
 * mit Literalen `(0, 1)`, und die drei anderen schalten dasselbe Bit je
 * Ambientezone an und aus.
 *
 * Dieser Port hat noch KEINEN Leser; die Maske wird gefuehrt, damit die API
 * ihren Zustand wirklich haelt, statt ihn wie bisher zu verwerfen. */
void pos_audio_group_set(int bit, int on);
int  pos_audio_group_enabled(int bit);
unsigned pos_audio_group_mask(void);

/* Stop and delete all AL sources + buffers (call before loading a new level). */
void pos_audio_clear_sources(void);

/* Returns 1 if OpenAL was initialised successfully. */
int  pos_audio_enabled(void);

#endif

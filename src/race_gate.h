/* race_gate.h -- das Starttor der Fahrpruefungs-Rennen (todo.md 540).
 *
 * GRUNDWAHRHEIT. `API[516]`/`[517]`/`[518]`/`[519]` hiessen in diesem Port
 * `bike_control_1`/`_2`/`bike_control_get`/`bike_control_3`, mit dem
 * ausdruecklichen Zusatz "individual roles not distinguished". Sie sind
 * keine Fahrzeugregler. Vier Funktionen eines Systems, dessen Namen seine
 * eigenen Assets nennen:
 *
 *     FUN_8c0c96e4()   -- Aufbau:
 *         Gate\gate_back   -> _DAT_8c270d68
 *         Gate\logo        -> _DAT_8c270d6c
 *         Gate\indicator   -> 24 Sprites bei 0x8c270d70
 *         Bike\RSCHECKL_Loop / RSCHECKP / RSCHECKF / RSCHECKB (4 Klaenge)
 *
 * Das ist das **Starttor** eines Rennens, mit 24 Anzeigen und vier
 * Klaengen. `FUN_8c0c9930` ist sein Takt; er zeichnet ausserdem
 * `"%s %s"` mit `JACK WADE` in `Font_Estile`.
 *
 * DIE VIER APIs, aus den Disassemblaten von `FUN_8c029490`/`8c029508`/
 * `8c029564`/`8c0295a0` und ihren vier Zielen:
 *
 *   API[518](rennen_index, kamera)  -> FUN_8c0c9f6c
 *       stufe = get_numbered_flag(0xc);      ; die Fortschrittsstufe
 *       FUN_8c032a72(kamera);                ; Kameraplatz umschalten
 *       wenn erstmalig: start_ms = (int)(1000 * _DAT_8c147b2c);
 *       _DAT_8c270de4 = rennen_index;
 *       return rennen_index <= stufe;        ; IST DAS RENNEN FREI?
 *
 *   API[516](tor_obj, x, y, z, kamera, "SzeneName") -> FUN_8c0ca1b8
 *       _DAT_8c270dd4 = tor_obj;             ; das Tor-Objekt
 *       _DAT_8c270de0 = kamera;
 *       DAT_8c151d24  = "SzeneName";
 *       0x8c270d58    = (x, y, z);           ; das Ziel der Durchfahrt
 *
 *   API[517](winkel_grad, x, y, z)          -> FUN_8c0ca008
 *       _DAT_8c270ddc = winkel * 3.14159274 / 180;   ; GRAD nach BOGENMASS
 *       0x8c270d58    = (x, y, z);           ; der Ort der Absage
 *
 *   API[519](x, y, z)                       -> FUN_8c0ca208
 *       *(float*)0x8c2e1584 = 100.0;         ; Tempo im Fahrzeugsatz
 *       FUN_8c070114(0, 0, 10);              ; Blende, Stil 10
 *       0x8c270d4c = (x, y, z);
 *       FUN_8c0ca04c(0);                     ; Fahrzeugziel setzen
 *
 * DER TAKT (`FUN_8c0c9930`, Schluss) ist ein Bildzaehler `DAT_8c151d20`
 * mit zwei Aesten, und der Ast wird von `API[518]`s Rueckgabe gewaehlt:
 *
 *   FREI (`_DAT_8c270dd8 != 0`):
 *       n == 1   : FUN_8c0c989c(tor_obj) -- Klang `RSCHECKB` AM TOR,
 *                  dann FUN_8c0204e8(tor_obj, 0) = Tor ausblenden;
 *                  danach Kamera auf `_DAT_8c270de0`.
 *       n <  50  : Fahrzeugziel = 0x8c270d58, Ort mitfuehren.
 *       n == 50  : FUN_8c09ff64(0, 10); FUN_8c070114(0, 1, 10)  -- Blende.
 *       n >  60  : DAT_8c151d18 = 0; FUN_8c095444(DAT_8c151d24)
 *                  -- SZENENWECHSEL auf den Namen aus API[516].
 *
 *   GESPERRT (`_DAT_8c270dd8 == 0`):
 *       n == 1   : FUN_8c070114(0, 1, 10)  -- sofort ausblenden.
 *       n >  10  : _DAT_8c2e1680 = winkel;      ; Fahrzeugausrichtung
 *                  0x8c2e1574 = 0x8c270d58;     ; Fahrzeugposition
 *                  *(float*)0x8c2e1584 = 0;     ; Tempo auf null
 *                  Kamera 0; FUN_8c070114(0, 0, 10)  -- einblenden.
 *
 * Also: das Tor faehrt den Spieler durch und wechselt die Szene, wenn das
 * Rennen freigeschaltet ist, und setzt ihn sonst mit Blende davor zurueck.
 *
 * WAS DAS WIDERLEGT. Die alten Etiketten nannten vier "bike controls".
 * Keine der vier Funktionen regelt irgendetwas am Fahrzeug im Sinne von
 * Lenken/Gas/Bremsen; drei setzen Daten fuer ein Tor, eine liest eine
 * Fortschrittsflagge. `API[518]`s Rueckgabe war in diesem Port eine feste
 * `0` -- also galt jedes Rennen als gesperrt.
 *
 * WAS HIER GEBAUT IST. Die **Entscheidung** und der **Takt**, nicht das
 * Fahrzeug: dieser Port hat keinen Fahrzeugsatz (`0x8c2e1574`), keine
 * Kameraumschaltung ueber `FUN_8c032a72` und keine Torsprites. Was er hat,
 * ist die Fortschrittsflagge 12 (`asb_numbered_flag_query`) -- und damit
 * ist `API[518]`s Rueckgabe echt statt geraten.
 *
 * Verwandt: die Rennen selbst stehen in `project_bike_race_checkpoints`
 * (API[491]/[486]/[490], die Kontrollpunkte). Dieses Tor ist ihr Eingang.
 */
#ifndef HH_RACE_GATE_H
#define HH_RACE_GATE_H

/* Flagge 0xc: die Fortschrittsstufe (`get_numbered_flag(12)`). */
#define RACE_GATE_TIER_FLAG    12

/* Assets aus `FUN_8c0c96e4`. */
#define RACE_GATE_DIR          "Gate\\"
#define RACE_GATE_SPRITE_BACK  "gate_back"
#define RACE_GATE_SPRITE_LOGO  "logo"
#define RACE_GATE_SPRITE_IND   "indicator"
#define RACE_GATE_INDICATORS   24            /* 0x18 */
#define RACE_GATE_SND_LOOP     "Bike\\RSCHECKL_Loop"
#define RACE_GATE_SND_P        "Bike\\RSCHECKP"
#define RACE_GATE_SND_F        "Bike\\RSCHECKF"
#define RACE_GATE_SND_B        "Bike\\RSCHECKB"

/* Zahlen aus dem Takt. */
#define RACE_GATE_LAUNCH_SPEED 100.0f        /* DAT_8c0ca24c */
#define RACE_GATE_FADE_STYLE   10
#define RACE_GATE_FADE_FRAME   50
#define RACE_GATE_END_FRAME    60
#define RACE_GATE_LOCK_FRAME   10
#define RACE_GATE_CLOCK_SCALE  1000.0f       /* DAT_8c0c9ff4: Millisekunden */
#define RACE_GATE_DEG2RAD_PI   3.1415927410125732f  /* DAT_8c0ca038 */
#define RACE_GATE_DEG2RAD_DIV  180.0f               /* DAT_8c0ca03c */

/* Die Phasen, die `race_gate_step()` meldet -- eine je Zweig des Taktes. */
typedef enum {
    RACE_GATE_IDLE = 0,     /* kein Tor aktiv */
    RACE_GATE_OPEN,         /* n == 1, frei: Klang am Tor, Tor aus, Kamera */
    RACE_GATE_FLY,          /* n < 50, frei: Durchfahrt */
    RACE_GATE_FADE,         /* n == 50, frei: Blende */
    RACE_GATE_WAIT,         /* dazwischen: nichts */
    RACE_GATE_SCENE,        /* n > 60, frei: Szenenwechsel */
    RACE_GATE_DENY,         /* n == 1, gesperrt: Blende */
    RACE_GATE_RESPAWN,      /* n > 10, gesperrt: zuruecksetzen */
    RACE_GATE_CHECK         /* (918) die ersten 5 s: Ausweispruefung, Zaehler steht auf 0 */
} RaceGatePhase;

/* (918) FUN_8c0c9930, Kopf (0x8c0c9968..0x8c0c9dc0): solange
 * t = 1000*Spielzeit - DAT_8c151d28 unter 5000 ms liegt, zeigt das Tor die
 * Pruefungstafel und haelt das Rad an (Gas 0, Bremse 1, Sperre); der
 * Bildzaehler DAT_8c151d20 wird dabei jedes Bild auf 0 gesetzt. -1 = keine
 * Pruefung (Tor aus oder vorbei). */
#define RACE_GATE_CHECK_MS 5000
int  race_gate_check_ms(void);

typedef struct {
    int   active;           /* DAT_8c151d1c */
    int   frame;            /* DAT_8c151d20 */
    int   start_ms;         /* DAT_8c151d28 */
    int   tier;             /* DAT_8c151d2c */
    int   race_index;       /* _DAT_8c270de4 */
    int   unlocked;         /* _DAT_8c270dd8 */
    int   gate_obj;         /* _DAT_8c270dd4 */
    int   camera;           /* _DAT_8c270de0 */
    char  next_scene[64];   /* DAT_8c151d24 */
    float dest[3];          /* 0x8c270d58 */
    float launch[3];        /* 0x8c270d4c */
    float heading;          /* _DAT_8c270ddc, im BOGENMASS */
} RaceGate;

const RaceGate *race_gate_state(void);
void race_gate_reset(void);

/* `API[518]`. Gibt zurueck, ob das Rennen freigeschaltet ist -- genau der
 * Wert, den das Skript als Verzweigung benutzt. */
int  race_gate_begin(int race_index, int camera_id);

/* `API[516]`, der Ast "frei". */
void race_gate_pass(int gate_obj, const float dest[3], int camera_id,
                    const char *next_scene);

/* `API[517]`, der Ast "gesperrt". Winkel in GRAD, wird zu Bogenmass. */
void race_gate_block(float heading_deg, const float pos[3]);

/* `API[519]`: Fahrzeug losschicken, Tempo 100, Blende Stil 10. */
void race_gate_launch(const float pos[3]);

/* Ein Bild des Taktes. Gibt die Phase dieses Bildes zurueck. */
RaceGatePhase race_gate_step(void);

/* HH_RACEGATE_TEST=1 */
void race_gate_selftest(void);

/* (769) DIE EINGABESPERRE `DAT_8c151d18` -- und warum sie hier NICHT gebaut ist.
 *
 * `FUN_8c04ceac`, der Bildtakt, liest das Pad nur, wenn sie 0 ist (750).
 * Eine Literalsuche findet drei Setzer und drei Loeser:
 *
 *     = 1   FUN_8c0ca04c (FAHRZEUGZIEL SETZEN), gerufen vom Start
 *           FUN_8c0ca208 = API[519], vom Tortakt und von API[512]
 *     = 1   FUN_8c0c9930 (Tortakt) bei Torankunft
 *     = 1   API[512]                            -- null Aufrufe
 *     = 0   FUN_8c0c9930, Ende beider Aeste; API[513]
 *
 * API[519] und API[513] haben IDENTISCHE Nachfrage (65 Aufrufe in denselben
 * 22 Skripten, 51 davon auf cd1). Aber sie liegen in GETRENNTEN
 * Zonenhandlern -- in S14_FA:
 *
 *     Zone 159:  API[143](152); API[519](18142, 173, -51673)   Filmkamera, Start
 *     Zone 157:  ... API[514](...); API[513]; API[143](0)      Freigabe, Kamera 0
 *
 * Das ist ein GESKRIPTETES FAHRSTUECK: die Filmkamera uebernimmt, das
 * Motorrad faehrt SELBST zu seinem Ziel (`FUN_8c0ca04c`), und erst in
 * Zone 157 bekommt der Spieler Kamera und Lenker zurueck.
 *
 * Genau deshalb ist die Sperre hier nicht verdrahtet. Ein erster Anlauf in
 * (769) hat sie gebaut -- Start sperrt, API[513] loest, bike_tick nullt die
 * Eingabe --, und er ist zurueckgenommen: ohne den Autopiloten, der das
 * Motorrad zum Ziel faehrt, rollt der Fahrer nach dem Start aus und
 * erreicht Zone 157 NIE. Die halbe Umsetzung waere ein Soft-Lock gewesen,
 * schlechter als gar keine (vgl. (749): einseitiger Bau ist schlechter).
 * Was fehlt, ist `FUN_8c0ca04c`s Fahrzeugziel; erst mit ihm lohnt die
 * Sperre.
 *
 * (917) GEBAUT, mit dem Autopiloten: race_gate_launch() ruft
 * bike_vehicle_target() (FUN_8c0ca208/FUN_8c0ca04c), bike_tick() faehrt
 * solange nach FUN_8c0ca0d4, API[513] und das Ende des Tortakts loesen.
 * Haelt die Port-Kollision das Rad 3 s fest, loest ein ausdruecklich als
 * Port-Notausgang gemeldeter Schutz die Sperre (kein ROM-Verhalten). */

/* ---- (691) the race clock and its countdown --------------------------
 *
 * FUN_8c0b1014: the race clock is a LOGIC-tick counter (_DAT_8c25b338,
 * +1 per FUN_8c0afa84 call while not paused, _DAT_8c247664 == 0) turned
 * into milliseconds with 1000 / (fps >> 1) -- 30 or 25 ticks a second.
 * FUN_8c0b06e0 (API[490], the JACK_WADE start checkpoint) resets it and
 * arms rec+0xc = now + 5000.  FUN_8c0afa84 then, every tick:
 *
 *     n = (rec+0xc - now) / 1000, floored          (seconds to the start)
 *     if (-2 <= n <= 3 && n != DAT_8c151b68) {
 *         FUN_8c0dc278(level script, 6, DAT_8c151b68, 0);   // the OLD value
 *         DAT_8c151b68 = n;                                  // ROM init -2
 *     }
 *     when now >= rec+0xc: the race is on (rec+0x28 = 3), rec+0xc = -1.
 *
 * So the level script's event-6 handler (LICENCE_x01: 3 / 2 / 1 show the
 * digits, 0 = GO and starts its one-second timer, -1 hides) sees the
 * value one second late -- "3" arrives when 2 s remain, GO when the start
 * time has passed by a second.  The 3/2/1/GO scripts count on that.
 *
 * Port: the countdown alone -- the bike, the checkpoints (FUN_8c0af6dc)
 * and the finish are not here, so a bike licence now RUNS and fails at
 * its target time instead of standing at 0 s forever. */
void race_clock_arm(void);              /* API[490]: start in 5 s */
void race_clock_tick(int steps);        /* per logic tick(s) */
int  race_clock_running(void);           /* (1318) the race runs (tracker state 3) */
int  race_clock_held(void);              /* (2039) on the grid, before the start */
int  race_start_old(void);
void race_clock_reset(void);            /* level teardown (API[492] too) */

#endif /* HH_RACE_GATE_H */

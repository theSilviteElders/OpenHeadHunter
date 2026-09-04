/* spider_pool.h -- "Ramirez's Spiders", der Mini-Boss der Bank.
 *
 * GRUNDWAHRHEIT (todo.md 496). Sieben ASB-APIs, dreizehn Aufrufstellen, EIN
 * Level: `S41_46_BANK.ASB`, `DSO_BANKSAFETYDOOR.ASB` und das Objektskript
 * `DSO_SPIDER.ASB`. Die Kette haengt an einem festen Vorrat von vier
 * Plaetzen bei `&DAT_8c25c108`, Schrittweite **0x3c**:
 *
 *     +0x00  int   lebt/Zustand      -- `FUN_8c0b69a4` bricht ab, wenn 0
 *     +0x04  vec3  POSITION           -- siehe unten
 *     +0x1c  float AUSRICHTUNG       -- Radiant, siehe unten
 *     +0x20  int   Leben              -- 100 beim Spawn
 *     +0x24  int   Ruecksetz-Timer    -- `(fps >> 1) * 5`, hier 150 Ticks
 *     +0x28  int   Zustand            -- 1 gespawnt, 9 Welle, 10 Nahkampf
 *     +0x2c  int   Pfadpunkt A  \_ beide beim Spawn gleich
 *     +0x30  int   Pfadpunkt B  /
 *     +0x34  ptr   das SICHTBARE Spinnenobjekt   (`Spider.AOB`)
 *     +0x38  ptr   das KOLLISIONSOBJEKT          (`Spider_Coll.AOB`)
 *
 * DER SATZ IST DIE WAHRHEIT, DAS OBJEKT FOLGT (todo.md 503). `FUN_8c0b630e`
 * kopiert die uebergebene Position mit `FUN_8c123e20()` nach `+0x04`, und
 * `FUN_8c0b5738` schreibt sie je Bild ins Objekt:
 *
 *     FUN_8c011130(slot->body + 8, &slot->pos)
 *
 * -- zweimal, an beiden Enden seines Zustandsautomaten. Wer die Position
 * stattdessen direkt ins Objekt schreibt, hat keinen Ort, an dem eine
 * Bewegung sie veraendern koennte; genau das war der Zustand bis (503).
 *
 * DIE AUSRICHTUNG GEHT DENSELBEN WEG (todo.md 504). Unmittelbar vor der
 * Positionszeile steht
 *
 *     FUN_8c0b51a4(&slot->facing);          normalisieren
 *     FUN_8c09acc8(slot->facing, body + 8); ins Objekt
 *
 * und `FUN_8c0b51a4` ist eine Winkelnormalisierung: eine Schleife, die
 * `DAT_8c0b51e8` addiert bzw. `DAT_8c0b51ec` benutzt, bis der Wert im
 * Bereich liegt. Die beiden Konstanten lesen sich aus dem Abbild als
 * **6.2831855** und **-3.1415927** -- 2*pi und -pi. `+0x1c` ist also ein
 * Winkel im Bogenmass, normalisiert auf -pi..+pi, und `FUN_8c0b5380` setzt
 * ihn beim Anlegen auf 0 (`piVar1[7] = 0`).
 *
 * Dieser Port legt ihn nach `obj->rot[1]`, den Gierwinkel -- dieselbe
 * Konvention, mit der `object.c` ueberall arbeitet (nur `rot[1]` gesetzt,
 * lokales +Z auf `(sin, 0, cos)`).
 *
 * Der Griff, den die Skripte herumreichen, ist das **Kollisionsobjekt**:
 * `FUN_8c0b64cc` (zuruecksetzen) und `FUN_8c0b69a4` (toeten) suchen beide
 * ueber `+0x38`. Nur `FUN_8c0b6adc` (Zugehoerigkeitstest) akzeptiert beide,
 * und genau deshalb gibt es ihn -- der Spieler trifft mal das eine, mal das
 * andere.
 *
 * WAS DIE FUENF APIS TUN
 *
 *   API[537]  FUN_8c0b5380  legt den Vorrat an: `Ramirez_Spiders\Spider` und
 *             `\Spider_Coll` ueber die Namensregistratur, dann vier Paare,
 *             ALLE mit geloeschtem Sichtbarkeitsbyte. Dazu ein
 *             `Spider_Interface`-Widget und der benannte Pfad
 *             `Spiders_Path`. Eine Aufrufstelle, in `S41_46_BANK.ASB`.
 *   API[540]  FUN_8c0b654c  der Schalter der ganzen Begegnung. Bei 0:
 *             alle acht Unterobjekte verstecken, den verfolgten Platz auf
 *             -1 und den Zaehler auf 0. Bei !=0 setzt der DC nur das Flag --
 *             sichtbar macht die Spinnen erst ihr eigenes Verhalten.
 *   API[539]  FUN_8c0b64cc  einen Platz zuruecksetzen: Timer neu, Animation
 *             zurueck auf Klammer 0.
 *   API[542]  FUN_8c0b69a4  einen Platz toeten. War es der VERFOLGTE, dann
 *             zusaetzlich Spielmodus 5 und Ereignis **0x1e** mit Wert 10 an
 *             das am Objekt verlinkte Skript -- die "letzte Spinne erledigt"-
 *             Meldung. (Ereignis 0x1e ist der dritte Alarmmechanismus, siehe
 *             todo.md (357).)
 *   API[544]  FUN_8c0b6adc  "gehoert dieser Griff zu einer Spinne?"
 *
 * WAS HIER NICHT DRIN IST. Das Verhalten selbst -- `FUN_8c0b51f4` (die
 * eigentliche Toetung samt Effekt), das Springen entlang `Spiders_Path`, das
 * `Spider_Interface`-Widget und die vier Klammern aus dem `.AAD` (ACTIVATE,
 * JUMP, MOVE, ELECTRIFIED). Dieses Modul ist der VORRAT: anlegen, verstecken,
 * zeigen, zuordnen, toeten. Das ist der Teil, den die Skripte anfassen, und
 * der Teil, fuer den dieser Port alles hat.
 */
#ifndef HH_SPIDER_POOL_H
#define HH_SPIDER_POOL_H

#define SPIDER_SLOTS 4

/* Leert den Vorrat, ohne Objekte anzulegen -- beim Levelwechsel. */
void spider_pool_reset_all(void);

/* API[537]s Fuellhilfe: der Aufrufer erzeugt die beiden Objekte (das
 * Erzeugen haengt am Archiv und lebt deshalb in asb_api.c) und traegt ihre
 * objman-Griffe hier ein. Versteckt beide, wie FUN_8c0b5380 es tut. */
void spider_pool_set_slot(int slot, int body_handle, int coll_handle);

/* API[538] / FUN_8c0b630e -- einen freien Platz belegen und die Spinne
 * SICHTBAR machen. Setzt Leben 100, Zustand 1, Timer 0, stellt beide
 * Unterobjekte auf `pos` und zeigt sie. Rueckgabe: der belegte Platz, oder
 * -1 wenn alle vier voll sind (der DC laeuft dann still aus).
 *
 * Der Aufrufer schickt danach Ereignis 0x1e mit Wert **0** an das erste
 * verlinkte Skript des Kollisionsobjekts -- das ist einer von drei Werten,
 * die dieses System an 0x1e haengt: 0 = gespawnt, 2 = Begegnung abgeraeumt
 * (API[543]), 10 = der verfolgte gefallen (API[542]). */
int  spider_pool_spawn(float x, float y, float z);

/* API[541] / FUN_8c0b6876 -- den Platz zum VERFOLGTEN machen: Zustand 10,
 * Timer 0, und der KOERPER wird versteckt (der Nahkampf laeuft ueber die
 * Kamera, nicht ueber das Modell). Den Moduswechsel auf 0x1d macht der
 * Aufrufer. */
void spider_pool_engage(int coll_handle);

/* API[543] / FUN_8c0b6a40 -- die ganze Begegnung abraeumen. Der Aufrufer
 * schickt VORHER je Platz Ereignis 0x1e mit Wert 2, so wie der DC es tut.
 *
 * Unterschied zu `spider_pool_enable(0)`, der beim Vereinheitlichen
 * verlorenginge: hier wird **nur das Koerperobjekt** versteckt, dort beide. */
void spider_pool_reset_encounter(void);

/* API[540] / FUN_8c0b654c. */
void spider_pool_enable(int on);
int  spider_pool_enabled(void);

/* API[539] / FUN_8c0b64cc -- `coll_handle` ist das Kollisionsobjekt.
 * Ohne Treffer passiert nichts, genau wie im ROM. */
void spider_pool_reset_one(int coll_handle);

/* API[542] / FUN_8c0b69a4 -- Rueckgabe KORRIGIERT in todo.md (500):
 *
 *     -1  kein Platz passte, oder er war schon tot -- nichts passiert
 *      0  getoetet
 *      1  getoetet, und es war der VERFOLGTE
 *
 * Die Dreiteilung ist noetig, weil der DC beim Toeten **zwei verschiedene**
 * Ereignisse feuert und (496) nur eines kannte. `FUN_8c0b69a4` ruft erst
 * `FUN_8c0b51f4`, und darin steckt `FUN_8c0dc278(coll->+0x18c, 0x1e, 1, 0)`
 * -- Wert **1**, immer beim Toeten. Erst danach, und nur wenn es der
 * verfolgte war, kommen Modus 5 und Wert **10** dazu.
 *
 * Damit ist der Wertesatz an Ereignis 0x1e vierteilig:
 *
 *      0   gespawnt              API[538] / FUN_8c0b630e
 *      1   getoetet              FUN_8c0b51f4       <- fehlte bis (500)
 *      2   Begegnung abgeraeumt  API[543] / FUN_8c0b6a40
 *     10   der verfolgte fiel    API[542] / FUN_8c0b69a4
 *
 * NICHT nachgebaut aus FUN_8c0b51f4: `*(u32 *)(*(u32 *)(coll + 0x1ec) + 4)
 * = 0` -- der Eintrag in der Lock-on-Registratur (siehe
 * [[project_perception_target_registry]]), die dieser Port nicht fuehrt --
 * und `FUN_8c06ffbc(...)`, der Toetungseffekt. */
int  spider_pool_kill(int coll_handle);

/* API[544] / FUN_8c0b6adc -- prueft BEIDE Unterobjekte je Platz. */
int  spider_pool_is_part(int handle);

/* ------------------------------------------------------------------ */
/* Die WELLE -- FUN_8c0b65d0 / FUN_8c0b63fc (todo.md 501)               */
/*                                                                      */
/* `FUN_8c0b65d0` laeuft je Bild aus `FUN_8c04d830`. Solange keine       */
/* Spinne aktiv ist (`DAT_8c151bf0 == 0`) und keine verfolgt wird,       */
/* zaehlt es `_DAT_8c25c1f8` von `(fps >> 1) * 5` = **150 Ticks** herab  */
/* und ruft bei 1 `FUN_8c0b63fc` -- die naechste Welle. Fuenf Sekunden   */
/* Nachschub, solange die Begegnung laeuft.                              */
/*                                                                      */
/* `FUN_8c0b63fc` misst mit `FUN_8c01155a(&DAT_8c2e1a64, punkt)` -- dem  */
/* Helden -- den Abstand zu vier festen Punkten bei `0x8c151c00`         */
/* (Schrittweite 0xc, also vec3) und spawnt an den **drei, die NICHT**   */
/* die dem Spieler naechste sind; Zustand danach 9. Die vier Punkte      */
/* bilden ein Rechteck auf einer Hoehe -- die Ecken des Raums.           */
/* ------------------------------------------------------------------ */

#define SPIDER_WAVE_TICKS ((60 >> 1) * 5)   /* 150, wie FUN_8c0b65d0 */

/* Der benannte Pfad `Spiders_Path` (todo.md 502).
 *
 * `FUN_8c0b5380` merkt sich ihn einmal (`_DAT_8c25c200 = FUN_8c0a1c68(...,
 * "Spiders_Path")`), und `FUN_8c0b630e` sucht beim Spawn mit
 * `FUN_8c0a1ce4(pfad, pos, &tmp)` den **naechstgelegenen Punkt** und legt
 * dessen Index in ZWEI Felder des Satzes: `+0x2c` und `+0x30`. Zwei Felder,
 * ein Wert -- gelesen als „wo bin ich" und „wohin will ich", beim Spawn
 * identisch.
 *
 * Der Port bekommt die Punkte von aussen gereicht, weil sie im `.AGD` des
 * Levels stehen (`agd_loader.h`, `AgdPath`) und dessen Datei in
 * `game_main.c` liegt. Ohne gesetzten Pfad bleibt der Index -1 -- der DC
 * bekommt dann von `FUN_8c0a1ce4` ebenfalls 0 zurueck, weil sein
 * Punktzaehler 0 ist. */
/* FUN_8c0b5738 heftet die Hoehe je Bild an den Boden:
 *
 *     *(float *)(slot + 8) = FUN_8c078758(&slot->pos) + <8.0 | 15.0>
 *
 * -- also XZ aus der Bewegung, Y aus dem Boden plus Abstand.
 * `FUN_8c078758` ist die Bodenabfrage der Engine (acht Aufrufer quer durch
 * Kamera, Gegner und Rennen); das Portgegenstueck ist
 * `asb_ground_height()`.
 *
 * KORREKTUR zu (505): dort stand, die zwei Zweige benutzten 8.0 und 15.0.
 * Falsch -- **beide** benutzen 8.0 (`DAT_8c0b6050` und `0x8c0b6100`); die
 * 15.0 (`_DAT_8c0b610c`) steht im Dekompilat hinter der Positionszeile und
 * gehoert nicht zum Bodenabstand. Was die Zweige trennt, ist die BEWEGUNG:
 * der eine bewegt und heftet an, der andere heftet nur an.
 *
 * WICHTIG: der DC heftet am SATZ, nicht am Objekt. Ein objektseitiger
 * ground-snap wuerde von push_position() im naechsten Bild ueberschrieben;
 * seit (503) ist der Satz die Wahrheit. */
#define SPIDER_GROUND_OFFSET 8.0f

/* Die Bodenabfrage wird hereingereicht, nicht hier verdrahtet: die
 * Kollisionsdaten liegen in `asb_api.c`, und dieses Modul soll davon nichts
 * wissen muessen -- derselbe Schnitt wie beim archivabhaengigen Spawnen und
 * beim Pfad. Ohne gesetzte Funktion bleibt die Hoehe, wie sie ist. */
typedef int (*SpiderGroundFn)(float x, float z, float *out_y);
void spider_pool_set_ground_fn(SpiderGroundFn fn);

/* ------------------------------------------------------------------ */
/* DIE BAHN -- FUN_8c0b5738, 0x8c0b5f8e..0x8c0b60a4 (todo.md 506)       */
/*                                                                      */
/* Aus dem Disassemblat, nicht aus Ghidra:                               */
/*                                                                      */
/*     if (*(int *)0x8c25c204 == 0) -> nur anheften, nicht bewegen       */
/*     fr4 = slot->facing                     (+0x1c)                    */
/*     FUN_8c0a7dc8(&lokal, fr4)   (0,0,1) um den Winkel gedreht         */
/*     FUN_8c0a79e4(&lokal, 600.0 / (fps >> 1))   skalieren              */
/*     FUN_8c0a78f0(&lokal, &slot->pos)           lokal += pos           */
/*     memcpy(&slot->pos, &lokal, 12)                                    */
/*     slot->pos[1] = boden + 8.0                                        */
/*                                                                      */
/* Also: **600 Einheiten je Sekunde in Blickrichtung**, bei 30 Ticks     */
/* also 20 je Bild, und die Hoehe kommt vom Boden. `FUN_8c0a78f0` ist    */
/* eine schlichte Vektoraddition (76 Aufrufer ROM-weit), `FUN_8c0a7dc8`  */
/* setzt (0,0,1) und dreht -- dieselbe Konvention wie `object.c`.        */
/*                                                                      */
/* WAS HIER NICHT STEHT: was `facing` veraendert. Die Spinne laeuft      */
/* geradeaus in ihre Blickrichtung; sie auf ihren Pfadpunkt auszurichten */
/* waere naheliegend und ist NICHT belegt -- diese Steuerung sitzt        */
/* woanders in den 828 Zeilen. Ohne sie zeigt jede frisch gespawnte      */
/* Spinne nach +Z (`FUN_8c0b5380` setzt den Winkel auf 0).               */
/* ------------------------------------------------------------------ */

#define SPIDER_SPEED_PER_SEC 600.0f     /* 0x8c0b603c */

/* `_DAT_8c25c204` -- der globale Schalter, den FUN_8c0b5738 abfragt.
 * `FUN_8c0b5380` setzt ihn beim Anlegen auf 0, also bewegt sich per
 * Vorgabe nichts; das ist ROM-treu und kein fehlender Aufrufer. */
void spider_pool_set_moving(int on);
int  spider_pool_moving(void);

#define SPIDER_PATH_MAX 64
void spider_pool_set_path(const float (*points)[3], int count);
int  spider_pool_path_count(void);
int  spider_pool_path_point(int slot);   /* +0x2c/+0x30, oder -1 */

/* Die Satzposition (`+0x04`). `spider_pool_tick()` schreibt sie je Bild in
 * das Koerperobjekt, wie FUN_8c0b5738 es tut -- damit gibt es eine Stelle,
 * an der eine spaetere Bewegung ansetzen kann. */
void spider_pool_set_position(int slot, float x, float y, float z);
const float *spider_pool_position(int slot);   /* 3 Floats, oder NULL */

/* Die Ausrichtung (`+0x1c`), im Bogenmass. Der Setzer normalisiert wie
 * `FUN_8c0b51a4` auf -pi..+pi; `spider_pool_tick()` schreibt sie je Bild
 * nach `obj->rot[1]`. */
void  spider_pool_set_facing(int slot, float radians);
float spider_pool_facing(int slot);

/* Je Bild aufrufen; `player_pos` ist die Weltposition des Spielers.
 * Tut nichts, solange noch eine Spinne aktiv oder eine verfolgt ist --
 * genau die Bedingung, unter der FUN_8c0b65d0 seinen Zaehler laufen
 * laesst. Rueckgabe: 1, wenn in diesem Bild eine Welle kam. */
int  spider_pool_tick(const float player_pos[3]);

/* FUN_8c0b63fc allein, ohne den Zaehler -- fuer die Sonde und fuer
 * Aufrufer, die den Zeitpunkt selbst bestimmen. Rueckgabe: Anzahl der
 * tatsaechlich gespawnten Spinnen (drei, wenn der Vorrat leer war). */
int  spider_pool_spawn_wave(const float player_pos[3]);

/* Der ausgelassene Punkt der letzten Welle, oder -1 -- fuer die Sonde. */
int  spider_pool_last_skipped(void);

/* Der verfolgte Platz (`_DAT_8c25c1fc`), oder -1. */
int  spider_pool_tracked(void);
void spider_pool_set_tracked(int slot);

/* Inspektion. */
int  spider_pool_count(void);          /* belegte Plaetze */
int  spider_pool_alive(int slot);
int  spider_pool_body(int slot);       /* objman-Griff, oder -1 */
int  spider_pool_coll(int slot);
int  spider_pool_timer(int slot);
int  spider_pool_state(int slot);   /* +0x28 -- 1 gespawnt, 10 im Nahkampf */
int  spider_pool_hp(int slot);      /* +0x20 -- 100 beim Spawn */
void spider_pool_dump(const char *why);

/* HH_SPIDER_TEST=1 -- siehe .c; wird aus API[537] gerufen. */
void spider_pool_selftest(void);

#endif /* HH_SPIDER_POOL_H */

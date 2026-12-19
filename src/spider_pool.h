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

/* (659) 1 if `handle` is a spider body or collision object of the pool. */
int  spider_pool_owns(int handle);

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

#include "video_mode.h"
/* 150 bei 60 Hz, 125 bei 50 -- `(fps >> 1) * 5`, wie FUN_8c0b65d0. */
#define SPIDER_WAVE_TICKS (video_tick_rate() * 5)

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
/* (1783) with the height: FUN_8c078758 takes the point, the Bank has storeys */
typedef int (*SpiderGroundFn)(float x, float y, float z, float *out_y);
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
/* KORREKTUR zu (506), todo.md (507): dieser Block ist **Zustand 10**,    */
/* nicht das Verhalten aller Spinnen. `FUN_8c0b5738` verteilt bei         */
/* 0x8c0b59cc auf neun Zustaende, und 0x8c0b5f8e haengt allein an der     */
/* Zeile `cmp/eq #10`. Der VORGABEzustand ist 3 (`mov #3,r2` nach         */
/* @(44,r15), gleich am Funktionsanfang) -- und der laeuft ganz anders,   */
/* siehe DER STREIFZUG weiter unten. Was (506) "die Bahn" nannte, ist     */
/* also die Bahn des VERFOLGTEN, nicht die des Streifzugs.                */
/* ------------------------------------------------------------------ */

#define SPIDER_SPEED_PER_SEC 600.0f     /* 0x8c0b603c */

/* `_DAT_8c25c204` -- der Schalter, den der Zustand-10-Block abfragt, und
 * nur der. `FUN_8c0b5380` setzt ihn beim Anlegen auf 0, also bewegt sich
 * per Vorgabe nichts; das ist ROM-treu und kein fehlender Aufrufer. */
void spider_pool_set_moving(int on);
int  spider_pool_moving(void);

/* ------------------------------------------------------------------ */
/* DER STREIFZUG -- Zustand 3, 0x8c0b5a1c..0x8c0b5c32 (todo.md 507)     */
/*                                                                      */
/* Der Vorgabezustand, und damit das, was eine Spinne normalerweise tut. */
/* Vier Helfer mussten dafuer erst gelesen werden, weil ihre Namen       */
/* nichts verraten -- und zwei davon haetten, blind benutzt, still das   */
/* Falsche getan:                                                        */
/*                                                                      */
/*   FUN_8c011574(a,b)  = (a.x-b.x)^2 + (a.z-b.z)^2                      */
/*        QUADRAT, und nur XZ. Die Schwelle 1600.0 ist deshalb ein       */
/*        Radius von **40** Einheiten, nicht von 1600.                   */
/*   FUN_8c01dd0e(von,ziel,winkel) = normalisiert(atan2(dx,dz) - winkel) */
/*        der vorzeichenbehaftete Kursfehler. Ueber FUN_8c098b88, das    */
/*        atan2(dx, dz) rechnet -- +Z ist 0, dieselbe Konvention wie     */
/*        `object.c` und wie die Bahn aus (506).                         */
/*   FUN_8c011526(a,b)  = |a-b|, echte 3D-Laenge (fipr + fsqrt)          */
/*   FUN_8c0114e0(v,s)  = v normalisieren und auf Laenge s bringen       */
/*        (fsrra; laesst v unveraendert, wenn |v|^2 == 0)                */
/*                                                                      */
/* Der Block, Zeile fuer Zeile:                                          */
/*                                                                      */
/*     if (dist2_xz(pos, pfad[jetzt]) < 1600) {    40 Einheiten          */
/*         vorher = jetzt;  jetzt = FUN_8c0b55b2(satz);                  */
/*     }                                                                 */
/*     normalisiere(&facing);                                            */
/*     d = FUN_8c01dd0e(&pos, &pfad[jetzt].pos, facing);                 */
/*     if (fabsf(d) > 0.1f) {           ERST DREHEN                      */
/*         facing += (d < 0) ? -0.1f : +0.1f;                            */
/*         normalisiere(&facing);                                        */
/*         return;                <- und in diesem Bild NICHT laufen     */
/*     }                                                                 */
/*     v = pfad[jetzt].pos - pos;       DANN LAUFEN                      */
/*     s = 150.0 / (fps >> 1);                                           */
/*     if (|pos - pos_vorheriges_bild| < 1.0) s /= 2;                    */
/*     FUN_8c0114e0(&v, s);  pos += v;                                   */
/*                                                                       */
/* Also: **0,1 rad je Tick drehen, dann laufen**. Und zwar mit dem       */
/* HALBEN Schritt, immer: die Vorbildposition `+0x10` wird ganz am       */
/* Anfang von `FUN_8c0b5738` aus `+0x04` gefuellt, noch vor jeder        */
/* Zustandsentscheidung, und dieser Zustand liest sie, BEVOR er etwas    */
/* bewegt -- der Abstand ist damit stets 0, die Bedingung `< 1.0` stets  */
/* wahr, der Vollschritt-Zweig aus Zustand 3 unerreichbar. Der Streifzug */
/* laeuft also mit **75 Einheiten je Sekunde**, 2,5 je Tick.             */
/*                                                                       */
/* Dass der Zweig trotzdem gebaut ist, hat einen Grund: Zustand 10 und   */
/* 11 lesen dasselbe Feld NACH ihrer Bewegung (0x8c0b5eb6, 0x8c0b60ae),  */
/* dort traegt der Vergleich. Nur EINE Schreibstelle, fuenf Lesestellen; */
/* welche etwas misst, entscheidet allein die Reihenfolge.               */
/*                                                                       */
/* Beachte: gelaufen wird auf den PUNKT zu, nicht in Blickrichtung. Der  */
/* Winkel dreht nur das Modell -- und sperrt den Schritt, solange er     */
/* mehr als 0,1 rad daneben liegt.                                       */
/*                                                                       */
/* `FUN_8c0b55b2` waehlt den naechsten Punkt: bei mehr als einem         */
/* Nachbarn per LCG (`FUN_8c0b6cc4(0, n)`, der bestaetigte RNG), und     */
/* zwar so lange neu, bis er NICHT der zuletzt verlassene ist -- ein     */
/* Zufallsweg ohne sofortige Kehrtwende. Bei genau einem Nachbarn nimmt  */
/* er ihn ohne Wuerfeln. Genau dafuer sind `+0x2c` und `+0x30` zwei      */
/* Felder; (502) sah sie beim Spawn gleich und konnte den Unterschied    */
/* nicht sehen.                                                          */
/* ------------------------------------------------------------------ */

#define SPIDER_ARRIVE_DIST2     1600.0f  /* 0x8c0b5b50 -- QUADRAT, XZ */
#define SPIDER_TURN_RATE        0.1f     /* 0x8c0b5b58 / 0x8c0b5b5c */
#define SPIDER_PATROL_PER_SEC   150.0f   /* 0x8c0b5c4c */

/* ------------------------------------------------------------------ */
/* DER ZUSTANDSWAEHLER -- 0x8c0b57bc..0x8c0b59b4 (todo.md 508)          */
/*                                                                      */
/* Der Teil, der aus dem Vorrat einen Gegner macht. Er laeuft je Bild    */
/* VOR dem Zustandsblock, rechnet einen Wunschzustand aus, und die       */
/* allerletzte Zeile der Funktion schreibt ihn zurueck nach `+0x28`:     */
/*                                                                      */
/*     wunsch = 3;                       Vorgabe: Streifzug             */
/*     ziel = held; ziel.y = boden(held) + 8.0;                         */
/*     if (FUN_8c0476e0(DAT_8c148ce0, &pos, &ziel, &satz) == 0)         */
/*         wunsch = 4;                   nichts im Weg -> gesichtet     */
/*     switch (zustand) {                                               */
/*       7:  if (d2xz < 400)   { wunsch = 5; break; }  wunsch = 7; brk; */
/*       5: 1: wunsch = zustand; break;                                 */
/*       2: 8: wunsch = 3; break;                                       */
/*       4:  if (wunsch == 4 && d2xz < 14400) wunsch = 7; break;        */
/*      10:  wunsch = 10; break;                                        */
/*      11:  wunsch = 11; koerper sichtbar; break;                      */
/*       9:  wunsch = 9;  break;                                        */
/*      sonst (0, 3, 6): der Sichtlinienbefund bleibt stehen            */
/*     }                                                                */
/*     if (timer > 0) { wunsch = 6; timer--; }   schlaegt alles         */
/*                                                                      */
/* `FUN_8c0476e0` ist die **Sichtlinie**: sie geht ueber FUN_8c045900   */
/* auf `FUN_8c045f7c`, die Strecke-gegen-Baum-Abfrage, und der Baum ist  */
/* `DAT_8c148ce0` -- der `_dec`-Baum, den 16 von 22 Strahlstellen im     */
/* ROM benutzen (siehe docs/formats.md). Die Schreibvorgaenge unmittelbar */
/* davor sind der Beweis: `satz+0x28 = 0x400` ist die Kategorie          */
/* `Visibility`, dieselbe Konstante wie in `FUN_8c01dfe8`, der           */
/* Sichtpruefung der normalen Gegner. Rueckgabe 0 = nichts getroffen =   */
/* freie Sicht.                                                          */
/*                                                                       */
/* Die zwei Schwellen sind wieder QUADRATE und wieder nur XZ: 400 sind   */
/* **20** Einheiten, 14400 sind **120**. Damit ist die Leiter            */
/*                                                                       */
/*     3 streift  --sieht--> 4 verfolgt  --120--> 7 nah  --20--> 5       */
/*                                                                       */
/* NICHT NACHGEBAUT: die vier `FUN_8c0dc278(..., 0x1e, n, m)`-Meldungen  */
/* des Waehlers. Grund ist kein Aufwand, sondern ein BEFUND: der         */
/* Meldeblock bei 0x8c0b57fe enthaelt einen nachweisbaren Fehler --      */
/*                                                                       */
/*     if (zustand == 4) { if (zustand == 10 || zustand == 11) {...}     */
/*                        else melde(4); }                              */
/*     else melde(3);                                                    */
/*                                                                       */
/* -- die inneren Vergleiche pruefen dieselbe Variable wie der aeussere, */
/* koennen also nie zutreffen; der `melde(5)`-Zweig ist unerreichbar.    */
/* Ghidra und das Disassemblat stimmen darin ueberein. Gemeint war       */
/* offensichtlich ein Vergleich des WUNSCHES gegen den Zustand, also     */
/* eine Meldung bei jedem UEBERGANG; gebaut ist eine Meldung in JEDEM    */
/* Bild. Welche der beiden Absichten ein Skript erwartet, ist aus dem    */
/* Code nicht zu entscheiden, und die Werte 3..6 kommen im bisher        */
/* belegten 0x1e-Wertesatz (0/1/2/10, siehe oben) gar nicht vor.         */
/* Deshalb: nicht raten, sondern offen lassen.                          */
/* ------------------------------------------------------------------ */

#define SPIDER_CLOSE_DIST2      14400.0f /* 0x8c0b5980 -- 120 Einheiten */
#define SPIDER_ATTACK_DIST2       400.0f /* 0x8c0b597c --  20 Einheiten */

/* Die Sichtlinie wird hereingereicht wie der Boden. Ohne gesetzte
 * Funktion gilt die Sicht als FREI -- das ist ROM-treu: `FUN_8c0476e0`
 * gibt bei fehlendem Baum 0 zurueck, und 0 heisst "nichts getroffen". */
typedef int (*SpiderLosFn)(const float a[3], const float b[3]);  /* 1 = frei */
void spider_pool_set_los_fn(SpiderLosFn fn);

/* ------------------------------------------------------------------ */
/* DIE VERFOLGUNG -- Zustand 4, 0x8c0b5c58..0x8c0b5dca (todo.md 508)    */
/*                                                                      */
/* Baugleich mit dem Streifzug, nur zeigt das Ziel auf den HELDEN und    */
/* der Pfad kommt nicht vor. Drei Unterschiede, alle drei bedeutsam:     */
/*                                                                      */
/*   - gedreht wird mit **0,2 rad je Tick**, doppelt so schnell         */
/*   - liegt der Kurs innerhalb 0,2, wird der Rest EXAKT ausgeglichen   */
/*     (`facing += d`) -- der Streifzug tut das nicht                   */
/*   - gelaufen wird mit `150/(fps>>1)` ohne Halbierung, also **5 je     */
/*     Tick** gegen 2,5 beim Streifzug. Der Halbierungszweig ist hier    */
/*     genauso tot wie dort, nur andersherum gebaut: der eine Zweig      */
/*     rechnet `K*2/2`, der andere `K*2`.                               */
/* ------------------------------------------------------------------ */

#define SPIDER_CHASE_TURN_RATE  0.2f     /* 0x8c0b5cf0 / 0x8c0b5cf4 */
#define SPIDER_CHASE_PER_SEC    150.0f   /* 0x8c0b5de4 */

/* ------------------------------------------------------------------ */
/* DER ABSTIEG -- Zustand 9, 0x8c0b61dc.. (todo.md 508)                 */
/*                                                                      */
/* Der Zustand, in dem `FUN_8c0b63fc` seine Wellen anlegt -- und er      */
/* erklaert, warum: die Spinne **sinkt**.                               */
/*                                                                      */
/*     h = FUN_8c077d9c(&pos);        Bodenabfrage                      */
/*     pos.y -= DAT_8c151bfc;         10.0 je Bild                      */
/*     if (h >= pos.y) { pos.y = h; wunsch = 3; }                       */
/*                                                                      */
/* Also: von der Deckenhoehe der Spawnecke herunter, und beim Aufsetzen  */
/* geht es in den Streifzug ueber. Nur Y, XZ bleibt.                     */
/*                                                                      */
/* Dazu passt die Ausnahme am Schluss der Funktion: fuer die Wuensche    */
/* **7, 11 und 9** wird die Bodenanheftung UEBERSPRUNGEN (nur der Winkel */
/* geht ins Objekt). Ohne diese Ausnahme wuerde die Anheftung den        */
/* Abstieg im selben Bild wieder aufheben.                               */
/*                                                                      */
/* `FUN_8c077d9c` ist nicht `FUN_8c078758`, sondern eine zweite, groessere */
/* Hoehenabfrage mit 22 Aufrufern. Dieser Port hat nur eine und benutzt  */
/* sie fuer beide -- eine bewusste Vergroeberung, keine Gleichsetzung.   */
/* ------------------------------------------------------------------ */

#define SPIDER_DESCENT_PER_TICK 10.0f    /* DAT_8c151bfc */

/* ------------------------------------------------------------------ */
/* DIE RESTLICHEN VIER BLOECKE -- 5, 6, 7, 11 (todo.md 509)             */
/*                                                                      */
/* Damit sind alle neun gelesen. Zwei davon sind umgesetzt, zwei nicht,  */
/* und beide Male ist der Grund ein Befund.                              */
/*                                                                      */
/* ZUSTAND 6 (0x8c0b5df0) -- vier Zeilen:                                */
/*                                                                      */
/*     if (zustand != 6) { FUN_8c0207f8(koerper); FUN_8c0204e8(koerper, 1); } */
/*                                                                      */
/* Beim Eintritt Klammer 1 abspielen, sonst nichts. Keine Bewegung, und  */
/* die Bodenanheftung laeuft (6 ist nicht 7/11/9). Dieser Port laedt die */
/* Spinnenklammern nicht, also ist 6 hier leer -- gelesen, nicht offen.  */
/*                                                                      */
/* UND 6 IST DER AUSGANG AUS 1. Der Waehler kennt keinen `case 6`, also  */
/* faellt eine Spinne aus 6 auf den Sichtlinienbefund, also auf 3 oder   */
/* 4. Da nur der Timer den Wunsch auf 6 setzt und nur `API[539]`         */
/* (`FUN_8c0b64cc`) den Timer fuellt, ist die Kette:                     */
/*                                                                      */
/*     API[538] spawnt -> Zustand 1, steht still                        */
/*     API[539] setzt Timer 150 -> Zustand 6 fuer fuenf Sekunden        */
/*     Timer leer -> 3 (oder 4, wenn die Sicht frei ist)                */
/*                                                                      */
/* Das erklaert (508)s offene Frage, warum eine einzeln gespawnte Spinne */
/* stehenbleibt: sie wartet auf `API[539]`.                              */
/*                                                                      */
/* ZUSTAND 5 (0x8c0b5f34) -- der Angriff, und er ist ein TOD:            */
/*                                                                      */
/*     if (verfolgter >= 0) {                                            */
/*         FUN_8c0b51f4(vorrat[verfolgter], 1);   den ALTEN toeten       */
/*         FUN_8c073870(5);                        Spielmodus 5          */
/*         FUN_8c0dc278(coll->+0x18c, 0x1e, 10, 0);                      */
/*         verfolgter = -1;                                              */
/*     }                                                                 */
/*     FUN_8c0b51f4(dieser, 1);                    und DIESEN            */
/*     _DAT_8c25c104 = 1;                                                */
/*                                                                       */
/* Die Spinne, die dem Helden auf 20 Einheiten nahekommt, verschwindet   */
/* also -- sie springt ihn an und hoert damit auf, ein Welt-Objekt zu    */
/* sein. Umgesetzt.                                                      */
/*                                                                       */
/* `_DAT_8c25c104` hat im ganzen Abbild **zwei Schreibstellen und keinen */
/* Leser**: hier die 1 und `FUN_8c0b5380` die 0. Gesucht per Literalscan */
/* (die einzige verlaessliche Methode, siehe todo.md 498), gefunden bei  */
/* 0x8c0b5614 und 0x8c0b602c -- mehr gibt es nicht. Es liegt vier Byte   */
/* VOR dem Vorrat, ist also ein Kopfwort des Moduls. Vermutlich der      */
/* Rest des unfertigen Zerrspiels (Modus 0x1d, Achsen 7/8); dieser Port  */
/* fuehrt es mit, benutzt es aber ebenso wenig.                          */
/*                                                                       */
/* ZUSTAND 7 (0x8c0b5e20) -- der Sprung. Nur zur HAELFTE umsetzbar:      */
/*                                                                       */
/*     if (zustand != 7) { anim zurueck; Klammer 2 }                     */
/*     if ((u16)koerper[0x1da] < (int)(0.5 + *0x8c147b38 * 12.0)) {      */
/*         normalisiere(&facing);                                        */
/*         d = FUN_8c01dd0e(&pos, &held, facing);                        */
/*         FUN_8c0b5174(&d, -0.2, +0.2);     klemmen                     */
/*         facing += d;                                                  */
/*     }                                                                 */
/*     FUN_8c045000(*0x8c148cb8, koerper, &vorbild, 0x400, 15.0);        */
/*     FUN_8c123e14(coll+8, koerper+8, 0x30);   Matrix auf den Stellv.   */
/*     FUN_8c09aeb2(koerper+8, &pos);           Matrix zurueck in den Satz */
/*                                                                       */
/* Gesteuert wird nur waehrend der ersten **12 Animationsbilder** (die   */
/* Konstante ist `(int)(0.5 + 1.0 * 12.0)`, also ein gerundetes 12), und */
/* zwar mit derselben 0,2 wie die Verfolgung -- nur als KLEMMUNG          */
/* geschrieben (`FUN_8c0b5174` ist ein schlichtes clamp), was den Rest   */
/* bei |d| < 0,2 in einem Ausdruck exakt ausgleicht.                     */
/*                                                                       */
/* Bewegt wird hier **gar nicht**. Die Bewegung kommt aus der ANIMATION: */
/* `FUN_8c045000` liest die Position aus der Objektmatrix, faehrt sie    */
/* mit Radius 15.0 gegen den `_col`-Baum von der Vorbildposition dorthin, */
/* schreibt sie zurueck und meldet, ob korrigiert wurde. Danach wandert  */
/* die Matrix auf das Kollisionsobjekt und die Position zurueck in den   */
/* Satz. Wurzelbewegung also. (1280) GEBAUT: Die Klammern sind geladen; */
/* JUMP (38 Bilder) traegt lokal z +313,7 (7 Bilder Ausholen bis -4,     */
/* dann ~35 je Bild). leap() legt die POS2-Spur per root_motion_step()   */
/* auf den Koerper (nur X/Z), faehrt die 15er-Kugel vom Vorbild dorthin  */
/* und lenkt nur bei Klammerbild < 12. HH_SPIDER_LEAP=0 = alt.           */
/*                                                                       */
/* ZUSTAND 11 (0x8c0b6124) -- der Flug, und im ausgelieferten Abbild     */
/* UNERREICHBAR:                                                         */
/*                                                                       */
/*     if (zustand != 11) { anim zurueck; Klammer 2 }                    */
/*     if (FUN_8c0470da(*0x8c148cb8, &vorbild, &pos, 2, &satz)) {        */
/*         FUN_8c0b51f4(dieser, satz != 0 ? 5 : 1);                      */
/*         FUN_8c073870(5); melde(0x1e, 10, 0); verfolgter = -1;         */
/*     }                                                                 */
/*                                                                       */
/* Also: fliegt, und stirbt beim Aufschlag. Nur schreibt **niemand** 11  */
/* nach `+0x28`: die vier Schreiber sind `FUN_8c0b630e` (1),             */
/* `FUN_8c0b63fc` (9), `FUN_8c0b6876` (10) und der Waehler, und dessen   */
/* `case 11` setzt 11 nur, wenn es schon 11 ist. Dasselbe gilt fuer 2    */
/* und 8. KORREKTUR (1783): 11 schreibt FUN_8c0b65d0 -- der Sprung der   */
/* GESTEUERTEN Spinne. Tot sind nur 2 und 8.                             */
/* ------------------------------------------------------------------ */

#define SPIDER_LEAP_TURN_CLAMP  0.2f     /* 0x8c0b5f18 / 0x8c0b5f1c */

/* Zustand 5 toetet selbst -- Spielmodus und Ereignis gehoeren aber nicht
 * zum Vorrat, genau wie bei `API[542]`. Deshalb ein Rueckruf:
 * `was_tracked` = 1 bedeutet, dass der DC zusaetzlich Modus 5 setzt und
 * Ereignis 0x1e mit Wert 10 schickt. */
/* (1783) `reason` = r5 of FUN_8c0b51f4, the mask of the blast there:
 * 1 = hurts the hero only, 5 = also objects (the jump into one, e.g. the Bank's door). */
typedef void (*SpiderKilledFn)(int slot, int was_tracked, int reason);
typedef void (*SpiderEventFn)(int slot, int what, int on);   /* event 0x1e, 3..6 */
void spider_pool_set_event_fn(SpiderEventFn fn);
typedef int (*SpiderHitFn)(const float from[3], const float to[3]);   /* 0 nothing, 1 world, 5 object */
void spider_pool_set_hit_fn(SpiderHitFn fn);
/* (1783) mode 29, read per logic tick by FUN_8c0b65d0; see spider_view.h */
void spider_pool_control(float steer, int a_pressed);
int  spider_pool_eye(float eye[3], float *yaw, unsigned *serial);
void spider_pool_set_killed_fn(SpiderKilledFn fn);

/* ------------------------------------------------------------------ */
/* DIE VIER KLAMMERN -- RAMIREZ_SPIDERS.AAD (todo.md 510)               */
/*                                                                      */
/* Die Zustandsbloecke rufen `FUN_8c0204e8(koerper, N)` mit N = 0, 1, 2 */
/* und `FUN_8c0b630e` beim Spawn mit N = 3 -- vier nackte Zahlen. Was   */
/* sie bedeuten, steht im Manifest daneben, 121 Byte gross:             */
/*                                                                      */
/*     ASEQ  NUMA 4                                                     */
/*       0 MOVE   1 ELECTRIFIED   2 JUMP   3 ACTIVATE                   */
/*     STAT ... EVNT ... END_                                           */
/*                                                                      */
/* Und die Zuordnung geht Punkt fuer Punkt auf:                         */
/*                                                                      */
/*     Zustand 3/4 (Streifzug, Verfolgung)  -> 0  MOVE                  */
/*     Zustand 6   (Timer, API[539])        -> 1  ELECTRIFIED           */
/*     Zustand 7/11 (Sprung, Flug)          -> 2  JUMP                  */
/*     Zustand 1   (frisch gespawnt)        -> 3  ACTIVATE              */
/*                                                                      */
/* Vier von vier. Das ist eine unabhaengige Bestaetigung der Lesart aus */
/* (509): dass Block 7 "der Sprung" ist, stand im Code nirgends -- es   */
/* war eine Deutung des Verhaltens. Das Manifest nennt die Klammer, die */
/* er abspielt, JUMP. Und `API[539]`, das dieser Port seit (496) als     */
/* "zuruecksetzen" fuehrt, spielt ELECTRIFIED: es ist der Stromschlag.  */
/*                                                                      */
/* Nebenbefund aus `FUN_8c0b64cc`: `API[539]` spielt selbst Klammer 0   */
/* (MOVE), und der Timer, den es im selben Atemzug setzt, schickt die   */
/* Spinne sofort in Zustand 6, dessen Eintritt Klammer 1 spielt. Die 0  */
/* ist also im selben Bild wieder weg. Nachgebaut wird trotzdem beides. */
/*                                                                      */
/* Die Indizes werden hereingereicht, nicht hier festgeschrieben:       */
/* `api_537` schlaegt sie mit `aad_find_clip()` im geparsten Manifest    */
/* NACH NAMEN nach. Dass sie bei dieser Datei 0..3 sind, ist ein        */
/* Ergebnis, keine Annahme. -1 heisst "nicht im Manifest" und schaltet  */
/* fuer diesen Zustand gar nicht um. */
void spider_pool_set_clips(int move, int electrified, int jump, int activate);
int  spider_pool_clip_of(int state);   /* Klammer fuer einen Zustand, oder -1 */

#define SPIDER_PATH_MAX 64
#define SPIDER_PATH_LINKS_MAX 8

/* Der Pfad ist ein GRAPH, kein Ring (todo.md 507).
 *
 * `FUN_8c0b55b2` liest je Punkt einen u16-Zaehler bei +0x10 und einen
 * Zeiger auf eine u16-Liste bei +0x14, bei Schrittweite 0x18 -- also genau
 * das Feldlayout, das `AgdPathPoint` in `agd_loader.h` schon fuehrt
 * (pos[3], field, link_count, links). Zwei unabhaengig hergeleitete
 * Layouts, dieselben Offsets.
 *
 * Der Port kopiert die Nachbarlisten hier herein, statt `agd_loader.h`
 * einzubinden -- derselbe Schnitt wie beim Spawnen und beim Boden. */
typedef struct {
    float          pos[3];
    int            link_count;
    unsigned short links[SPIDER_PATH_LINKS_MAX];
} SpiderPathPoint;

void spider_pool_set_path(const SpiderPathPoint *points, int count);
int  spider_pool_path_count(void);
int  spider_pool_path_point(int slot);        /* +0x2c, oder -1 */
int  spider_pool_prev_path_point(int slot);   /* +0x30, oder -1 */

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

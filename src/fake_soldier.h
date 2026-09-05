/* fake_soldier.h -- die "fake soldiers" aus S37_39_MALL_SHOP, API[584]..[587].
 *
 * GRUNDWAHRHEIT (todo.md 513). Vier APIs, ein einziges Skript, und eine
 * geschlossene Kette:
 *
 *     API[584] init_fake_soldier_pool(3)
 *     API[585] spawn_fake_soldier(...)      -> Griff -> arr[0..2]
 *     API[586] attach_laser_sight(arr[i], 1, 2, 10, 4, 50.0)
 *     API[587] set_field_0x4c(arr[i], 0/1)
 *
 * DIE ABSAGE VON (490) WAR ZU FRUEH. Dort stand: der Vorrat "legt kein
 * Modell an, sondern nur Saetze -- zu sehen waere hier also nichts". Der
 * erste Halbsatz stimmt (`FUN_8c07043c` ist reine Satzverwaltung), der
 * zweite folgt nicht daraus. Der Verbraucher steht woanders:
 *
 *     FUN_8c0705a0, 524 Zeilen, gerufen je Bild aus FUN_8c04d830
 *
 * und was er tut, sagen seine Aufrufziele:
 *
 *     FUN_8c0470da(DAT_8c148ce0, von, nach, 1, treffer)   Strahl gegen `_dec`
 *     FUN_8c0b6cc4(-5, 5)   dreimal                       Streuung je Achse
 *     FUN_8c06f842(&punkt)                                Einschlageffekt
 *     FUN_8c05da66()  -> FUN_8c05ddcc(gegner, flags)      GEGNERALARM
 *     FUN_8c0d80c8 / FUN_8c0d6462 (zweimal)               Klangemitter
 *
 * Das ist kein unsichtbarer Datensatz, das ist **Phantom-Beschuss**: die
 * "fake soldiers" schiessen, der Strahl trifft die Welt, der Einschlag
 * macht einen Effekt und Laerm, und der Laerm alarmiert die echten Gegner.
 * Ein Hinterhalt ohne modellierte Schuetzen.
 *
 * > Eine Absage, die den ERZEUGER misst und ueber das SYSTEM urteilt,
 * > misst die falsche Funktion.
 *
 * DER SATZ, aus dem Disassemblat von `FUN_8c07043c` (Schrittweite 0x98,
 * Basis `DAT_8c14b418`, Zaehler `DAT_8c14b41c`, Kapazitaet `DAT_8c14b420`):
 *
 *     +0x00  vec3   Schuetzenposition            (Parameter a)
 *     +0x0c  vec3   Winkel, laufend              (Euler a->b)
 *     +0x18  vec3   Winkel, Ausgangslage         (derselbe Euler)
 *     +0x24  vec3   dritter Parameter
 *     +0x30  vec3   (0,0,0)                      FUN_8c0a78a2
 *     +0x48  int    0
 *     +0x4c  float  0                            <- hier schreibt API[587]
 *     +0x50  int    0
 *     +0x54  int    0
 *     +0x64  vec3   Kopie von +0x00              FUN_8c011130
 *     +0x94  int    0
 *
 * Der Winkel kommt aus `FUN_8c098b88(&DAT_8c23fc74, a, b)` -- dieselbe
 * Blickwinkelfunktion, die (507) fuer die Spinnen gelesen hat: `atan2(dx,
 * dz)` mit +Z als 0. Zweimal abgelegt, laufend und als Ausgangslage; das
 * Schwenken zwischen beiden macht der Bildverbraucher.
 *
 * WAS HIER NICHT DRIN IST. `FUN_8c0705a0` (der Beschuss) und `API[586]`
 * (das Laservisier, ein eigener 72-Byte-Vorrat mit dem Fehlertext "Too
 * many laser sights"). Beides sind eigene Schritte. Dieses Modul ist der
 * VORRAT -- anlegen, belegen, beschreiben --, und das ist genau der Teil,
 * den die vier APIs anfassen.
 */
#ifndef HH_FAKE_SOLDIER_H
#define HH_FAKE_SOLDIER_H

/* Der DC allokiert `count * 0x98` zur Laufzeit; das Skript fordert 3 an.
 * Ein festes Maximum ist hier die einfachere Wahl und wird gemeldet, wenn
 * es greift -- der DC bricht an derselben Stelle mit "Too many fake
 * soldiers created!" ab. */
#define FAKE_SOLDIER_MAX 16

/* API[584] / FUN_8c07039c -- Kapazitaet setzen, Zaehler auf 0. */
void fake_soldier_init(int count);

/* API[585] / FUN_8c07043c. `from` ist die Schuetzenposition, `to` der
 * Punkt, auf den gezielt wird (daraus der Winkel), `extra` der dritte
 * Vektor. Rueckgabe: der Platz, oder -1 wenn voll. */
int  fake_soldier_spawn(const float from[3], const float to[3], const float extra[3]);

/* API[587] / FUN_8c02a52c -- `*(float *)(satz + 0x4c) = wert`. */
void fake_soldier_set_field_4c(int slot, float value);

/* FUN_8c0703f0 -- `+0x48` jedes Satzes auf 0. Kein API haengt daran; der
 * DC ruft es aus dem Bildverbrauch. Hier gefuehrt, damit die Funktion
 * benannt bleibt statt verloren zu gehen. */
void fake_soldier_clear_field_48(void);

/* FUN_8c0703e0 -- Zaehler UND Kapazitaet auf 0 (Levelwechsel). */
void fake_soldier_reset_all(void);

/* Inspektion. */
int          fake_soldier_count(void);
int          fake_soldier_capacity(void);
const float *fake_soldier_pos(int slot);     /* +0x00 */
const float *fake_soldier_angle(int slot);   /* +0x0c, laufend */
const float *fake_soldier_angle0(int slot);  /* +0x18, Ausgangslage */
float        fake_soldier_field_4c(int slot);
int          fake_soldier_field_48(int slot);

void fake_soldier_dump(const char *why);

/* HH_FAKE_SOLDIER_TEST=1 -- aus API[584] gerufen. */
void fake_soldier_selftest(void);

#endif /* HH_FAKE_SOLDIER_H */

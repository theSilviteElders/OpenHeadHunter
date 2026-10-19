#ifndef HH_LASER_SIGHT_H
#define HH_LASER_SIGHT_H

/* laser_sight -- Laservisiere der Gegner und ihr Entdeckungspegel. (903)
 *
 * ================= Grundlage im ROM =================
 *
 * API[188] (`FUN_8c0245c4`) traegt einen Gegner in die Tabelle von
 * `FUN_8c092ce8` ein: 10 Plaetze bei 0x8c2475f8, Schrittweite 8, Zaehler
 * `DAT_8c150e0c`, Abbruch "Too many laser sights". Jeder Platz haelt zwei
 * Zeiger: a = aiobj+0x1c8 (die Waffenmatrix, 3x4) und b = aiobj+0xb0.
 *
 * `FUN_8c092d38`, der Zeichner, je Bild:
 *   - Puls p = DAT_8c150e10, Richtung DAT_8c150e14: +-5 je Aufruf
 *     zwischen 0 und 90 (bei 90 abwaerts, bei 0 aufwaerts).
 *   - je Platz nur, wenn *b >= 0,1 (0x8c092db8).
 *   - Start = Translation der Waffenmatrix (FUN_8c09aeb2), Richtung =
 *     Zeile 1 (m[4..6], FUN_8c09ae56) mal 3000 (0x8c092e9c).
 *   - Ist der `_dec`-Baum DAT_8c148ce0 da, kuerzt FUN_8c0470da das Ende
 *     auf den Treffer; Abfragewort im Treffersatz (+0x28) = 0x1400.
 *   - FUN_8c017230(start, ende, (p<<24)|0xff0000, ((90-p)<<24)|0xff0000,
 *     3.0, .., 80): beide Punkte auf den Schirm, ein 3 Pixel breites
 *     rotes Band, Alpha p am Anfang, 90-p am Ende.
 *
 * `aiobj+0xb0` ist der ENTDECKUNGSPEGEL (0..1), nicht ein Waffenschalter.
 * Er laeuft im Gegnertakt `FUN_8c0fb6f0` (0x8c0fc2da..0x8c0fc52e):
 *   - +0xb8 = 1, wenn +0x320 (Zielerfassung) oder +0x32c oder +0xd8 oder
 *     +0xd4 steht.
 *   - Mit +0xb8: Feder `FUN_8c0fa6f4(&b0, &ac, 1, 0,4, k)`, k = 0,4 unter
 *     einem Pegel von 0,4, sonst k = Pegel; ueber 0,99 wird 1.
 *   - Ohne: +0xb4 = Pegel, Feder `FUN_8c0fa6f4(&b0, &ac, 0, 0,2, 0,2)`;
 *     ist die Geschwindigkeit +0xac 0 und der Pegel < 0,001, wird er 0.
 *   - `FUN_8c0fa6f4(val, vel, ziel, a, k)`: vel laeuft mit a*dt auf das
 *     Ziel zu (dort geklemmt), val += clamp(k*dt, 0, 1) * (vel - val);
 *     dt = *0x8c147b44 = 1 je 30-Hz-Takt.
 *
 * Die Zielerfassung +0x320 setzen die feindlichen Ziele: FindHero (1,
 * ueber `FUN_8c0ddcb8(e,1)` bzw. das Unterziel `FUN_8c0ddd2c`), 2
 * (`FUN_8c0641cc`), Avoid_Danger 0x11 (ueber `FUN_8c065754`), Alerted 0x13,
 * Alerted_By_Sound 0x2a, Greywolf 0x16/0x19, dazu einige Unterziele.
 * API[190] (`FUN_8c02463c`) setzt +0xb0 = +0xbc = +0x320 = +0x324 = Wert.
 *
 * Berichtigung zu (885): die dort als Schreiber 1 und 2 gefuehrten
 * Stellen in `FUN_8c0f2ff4` (0x8c0f405e, 0x8c0f723a) gehoeren NICHT zum
 * Gegner. `FUN_8c0f2ff4` hat genau einen Aufrufer (0x8c0f1de2) und
 * bekommt den festen Satz 0x8c2e156c -- dieselbe Feldnummer in einer
 * anderen Struktur.
 *
 * ================= Was dieser Port daraus macht =================
 *
 * Pegel und Feder sind woertlich. Die Zielerfassung kommt aus dem
 * Ziel-Stand-in des Ports (asb_api.c): erfasst, solange das aktive Ziel
 * eines der oben genannten ist. Die Waffenmatrix gibt es im Port nicht;
 * der Start ist derselbe Muendungspunkt, aus dem der Port schiesst, die
 * Richtung die Blickrichtung des Gegners (ein Rueckruf liefert beides).
 */

#define LASER_SIGHT_MAX 10                 /* FUN_8c092ce8: "Too many laser sights" */
#define LASER_SIGHT_MAX_ENEMIES 64

/* FUN_8c092ce8 ueber API[188]; Rueckgabe Platz oder -1 (voll). */
int   laser_sight_add(int enemy);
int   laser_sight_count(void);
void  laser_sight_reset(void);

/* Ein 30-Hz-Takt des Entdeckungspegels (0x8c0fc2da..0x8c0fc52e). */
void  laser_detect_tick(int enemy, int targeting);
/* API[190]: +0xb0 = +0xbc = Wert. */
void  laser_detect_set(int enemy, float v);
float laser_detect_level(int enemy);

/* Muendung und Richtung (Einheitsvektor) eines Gegners; 0 = keiner. */
typedef int (*LaserMuzzleFn)(int enemy, float pos[3], float dir[3]);
/* Strahltest gegen `_dec`: 1 und `hit` gefuellt bei Treffer. */
typedef int (*LaserTrimFn)(const float a[3], const float b[3], unsigned mask, float hit[3]);

/* FUN_8c092d38: einmal je gezeichnetem Bild, mit der Weltkamera aktiv. */
void  laser_sight_draw(LaserMuzzleFn muzzle, LaserTrimFn trim);
int   laser_sight_drawn(void);             /* Linien im letzten Aufruf */

#endif

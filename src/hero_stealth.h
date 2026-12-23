/* hero_stealth.h -- (728) der lautlose Angriff von hinten.
 *
 * Die erste Haelfte von `FUN_8c10ee2c` (die zweite ist der Posen-
 * sequenzer aus (721)/(722)) ist Jacks **Stealth-Angriff**, und er ist
 * ein Ein-Schlag-Tod. Der Ablauf, Adresse fuer Adresse:
 *
 *   0x8c10eef2  `fsca` auf ctx+0x88 (die Koerpergier; 10430,378 = 65536/2pi)
 *               liefert Sinus und Kosinus; damit dreht `FUN_8c0a7ce0` den
 *               lokalen Vektor (0, 0, **-90**) -- 0x8c10efac -- in die
 *               Weltrichtung, und `FUN_8c0a78f0` legt ihn an Jacks
 *               Objektposition (obj+8) an. Also eine Strecke von
 *               **90 Einheiten nach vorn**.
 *   0x8c10ef5c  Kategorienschranke **0x1000**, dann
 *               `FUN_8c046e96(DAT_8c148ce0, von, nach, 2, treffer)` --
 *               der `_dec`-Baum.
 *   0x8c10ef90  Das getroffene Objekt geht durch `FUN_8c05b92a` (Suche im
 *               Gegnerfeld DAT_8c14b0bc, Schrittweite 0x4d3c, Feld +0x1c =
 *               Objektnummer) nach **ctx+0x29c**.
 *   0x8c10f000  Es zaehlt nur, wenn `aiobj+0x28 == 0` (der Gegner steckt in
 *               keiner Sonderhandlung), ctx+0x1fc == 0 (nicht geduckt) und
 *               ctx+0x108 == 0.
 *   0x8c10f0cc  **|wrap(aiobj+0x74 - ctx+0x88)| < pi/3** -- Gegnergier
 *               gegen Heldengier, also blicken beide in dieselbe Richtung:
 *               Jack steht HINTER ihm. Dazu ein zweiter Test gegen
 *               aiobj+0x34 (nicht nachgebaut).
 *   0x8c10f1f8  Ein Modusglobal muss 0 oder 1 sein, und dann muss die
 *               **Padtaste 2 = A** gedrueckt sein (reference_pad_mapping).
 *   0x8c10f1c0  Trifft alles zu: `FUN_8c05cb50(gegner)` setzt im Postfach
 *               enemy+0x114 das Bit **0x1000**, und Jack geht in Zustand
 *               ctx+0x194 = **75**, Unterzustand 5, mit ctx+0x184 = 0,25.
 *
 * Bit 0x1000 heisst im Korpus **`Stealth_Attacked`**: 87 `.PPF`-Bloecke
 * tragen genau die Maske 4096, alle mit Prioritaet 22 und dem Filter
 * „alle Ziele", und alle schieben Subgoal **41**. Und Subgoal 41 ist
 * `FUN_8c0e1ec0`, das die Zeichenkette `"Stealth Attacked"` in die
 * Warteschlange kopiert; ausgefuehrt wird es von `FUN_8c059f84` Fall 0x29
 * ueber `FUN_8c01beac`, und das tut zwei Dinge: „Play Other Anim" mit
 * Clip **9 oder 10** (vorn/hinten, ueber ein Vorzeichen entschieden) und
 * `enemy+0x114 |= 8` -- **Died**. Der Gegner ist sofort tot.
 *
 * Was der Port davon baut: die Geometrie und den Tod. Zwei Abweichungen:
 *   - Statt der `_dec`-Strecke mit Kategorie 0x1000 misst er die
 *     Entfernung zum Gegner (der Port hat fuer Gegner keine
 *     `_dec`-Stellvertretergeometrie, an der die Strecke haengen koennte).
 *   - Der Tod laeuft ueber `asb_enemy_hit(..., HERO_STEALTH_DAMAGE, 1, ...)`,
 *     den bestehenden Trefferpfad aus (642) -- der spielt die Fallanimation
 *     und zaehlt den Kill, wie `FUN_8c01beac` es tut.
 * Jacks eigener Zustand 75 (die Angriffsanimation) fehlt: dafuer hat der
 * Port keine Zustandsmaschine des Helden.
 *
 * (1831) Der Feuerknopf leitet beide Handlungen jetzt auch ein, wenn ein
 * Gegner vor der Waffe steht (hero_aim_pose_close_enemy: die `_dec`-Strecke
 * gegen seine Trefferquader).
 *
 * Taste: **Q** (der DC nimmt A, das im Port an der .ASW-Ladehilfe haengt).
 * HH_HERO_STEALTH=0 schaltet ab, HH_HERO_STEALTH_TRACE=1 misst. */
#ifndef HERO_STEALTH_H
#define HERO_STEALTH_H

#define HERO_STEALTH_REACH   90.0f       /* 0x8c10efac */
#define HERO_STEALTH_CONE    1.0471976f  /* 0x8c10f0cc = pi/3 */
#define HERO_STEALTH_DAMAGE  9999.0f     /* FUN_8c01beac setzt Died, kein Schaden */
#define HERO_PUSH_CLIP       "PUSH_ENEMY"      /* (1009) Zustand 4, Clip 74 */
#define HERO_PUSH_FRAME      5.0f              /* 0x8c10855c: Bild 5 -> FUN_8c05cb10 */
#define HERO_STEALTH_CLIP    "STEALTH_ATTACK"  /* Jacks Zustand 75; die Datei liegt in HERO/OBJECT/JACK */

struct GameObject;

/* Der Gegner, den Jack gerade lautlos angreifen koennte, oder -1.
 * hero_yaw ist ctx+0x88. */
int  hero_stealth_target(const struct GameObject *hero);

/* (1831) the fire button with the gun down and enemy i against him: the
 * next hero_stealth_tick() pushes or kills him. */
void hero_stealth_press(int i);

/* (1832) hero state 4/5 runs: the stick does not move him */
int  hero_stealth_owns(void);

/* Ein Bild. `pressed` = die Taste in diesem Bild neu gedrueckt.
 * Gibt den getroffenen Gegner zurueck oder -1. */
int  hero_stealth_tick(const struct GameObject *hero, int pressed);

/* Die Angriffsanimation laufen lassen und danach zurueckblenden. */
void hero_stealth_anim_tick(struct GameObject *hero, float dt);

void hero_stealth_reset(void);
/* (1130) the attack clip is still running */
int  hero_stealth_busy(void);

#endif

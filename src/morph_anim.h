/* morph_anim.h -- der Aufrufer fuer den Vertex-Morph (todo.md 548).
 *
 * (546) hat `.AMA` gelesen, (547) die `MIXS`-Deltas abgelegt und
 * `aob_morph_apply()` gebaut. Beides zusammen ergab noch keine Bewegung:
 * es fehlte der Teil, der je Bild ein Gewicht auswaehlt. Das ist hier.
 *
 * DIE BILDRATE STEHT NICHT IN DER DATEI. Eine `.AMA` traegt dieselbe
 * Bewegung zweimal, fuer 60 und fuer 50 Hz (todo.md 546), und `ama_load()`
 * waehlt ueber `video_60hz()` die passende. (1723) Das ROM zaehlt je
 * OBJEKTTAKT ein Bild weiter (FUN_8c0f1d84), also 30 bzw. 25 je Sekunde --
 * wie bei `.AOA`; die frueher hier behaupteten 60/50 waren falsch.
 *
 * `LOOP` sagt, ob der Satz umlaeuft. Gezaehlt ueber alle 49 Dateien:
 * **13 tragen die Flagge, 36 nicht** (nach eindeutigen Namen: 13 gegen 11 --
 * `SEWER_RAT_*` liegt achtfach im Korpus). Die Aufteilung liest sich, wie
 * man es erwartet: Palmen, Fahnen, Banderole, `RNG_BANDANA` und die
 * sitzenden Koerper laufen um; Schockwellen, die Laserexplosion und
 * `FX_LAB_*` nicht. **Eine Ausnahme, die nicht wegerklaert wird**:
 * `SEWER_RAT_WALK` traegt `LOOP` NICHT, obwohl ein Laufzyklus umlaufen
 * sollte. Die Ratte bekommt ihre Klammern von `Rats_Initialize`
 * (`FUN_8c0b7080`), nicht von einem Skript -- ob der Aufrufer dort selbst
 * wiederholt, ist ungelesen.
 *
 * Der Zustand liegt hier und nicht in `GameObject`, damit `object.c` -- eine
 * Datei mit fremder, unfertiger Arbeit -- nur zwei Aufrufzeilen braucht.
 */
#ifndef HH_MORPH_ANIM_H
#define HH_MORPH_ANIM_H

struct GameObject;

/* Sucht `<Modellpfad ohne Endung>.AMA` im laufenden Archiv und haengt sie an
 * `obj`. Ergebnis: 1 wenn eine Spur angehaengt wurde. Ein Objekt ohne
 * passende Datei -- der Normalfall -- kostet nichts. */
int  morph_anim_attach(struct GameObject *obj, const char *aob_path);

/* Zaehlt die Zeit weiter und schreibt die Gewichte in die Vertices des
 * Objektmodells. Ergebnis: 1 wenn dieses Bild wirklich gemorpht wurde. */
int  morph_anim_update(struct GameObject *obj, float dt);

/* (777) 1 when the object's track has no LOOP and stands at its end
 * (and when there is no track at all). */
int  morph_anim_finished(struct GameObject *obj);

/* (1722) FUN_8c0ca634(obj, 0): die Spur von vorn. */
void morph_anim_restart(struct GameObject *obj);

/* Loest die Spur eines Objekts wieder. */
void morph_anim_release(struct GameObject *obj);

/* Alles vergessen -- beim Archiv-/Szenenwechsel. */
void morph_anim_reset(void);

/* Wie viele Objekte gerade eine Spur halten (fuer Protokoll und Test). */
int  morph_anim_active_count(void);

/* HH_MORPHANIM_TEST=1 */
void morph_anim_selftest(void);

#endif /* HH_MORPH_ANIM_H */

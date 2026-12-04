/* vr_status.h -- die drei Statusleuchten der Fahrprüfung (todo.md 538).
 *
 * GRUNDWAHRHEIT. `API[536]` ist ein Sieben-Wege-Verteiler
 * (`FUN_8c029984` -> `FUN_8c092f88`) mit **111 Aufrufstellen in 17
 * verschiedenen `LICENCE_*`-Leveln** -- nach der Korrektur aus (537) der
 * breiteste inerte Handler des Korpus. Sein Kopf hat noch eine
 * Vorschaltung:
 *
 *     if (modus == 0 && _DAT_8c2e1ab0 > 0.0f) modus = 1;
 *
 * Die sieben Zweige:
 *
 *     0 -> FUN_8c093e8c
 *     1 -> prueft `_DAT_8c247660 == 1`, dann weiter
 *     2 -> FUN_8c093...
 *     3 -> FUN_8c0941d4(arg2); FUN_8c0941b4(0); _DAT_8c247658 = arg3
 *     4 -> FUN_8c0942e4()            <- DAS HIER
 *     5 -> FUN_8c093d40(1)
 *     6 -> FUN_8c09436c()
 *
 * NUR MODUS 4 IST HIER GEBAUT, und zwar weil er nichts anderes tut als
 * laden -- die anderen sechs bedienen das Menue-Widget (`FUN_8c11d350`
 * anlegen, `FUN_8c11d458` Eintrag, `FUN_8c11d62c` zeigen,
 * `FUN_8c11dca0` takten), das dieser Port nicht hat.
 *
 * MODUS 4, `FUN_8c0942e4`, woertlich:
 *
 *     if (FUN_8c073980() == 6) return;        ; Spielmodus 6 = MOTORBIKE
 *     if (_DAT_8c150e44) return;              ; steht schon
 *     _DAT_8c150e44 = arena_alloc(16);
 *     rec[0] = FUN_8c095930("VR_Green");
 *     rec[1] = FUN_8c095930("VR_Yellow");
 *     rec[2] = FUN_8c095930("VR_Red");
 *     rec[3] = rec[2];
 *
 * `FUN_8c095930` ist die Lightmap-Registratur aus (536) -- die drei
 * Symbole liegen tatsaechlich als `VR_GREEN.PVR`/`VR_YELLOW.PVR`/
 * `VR_RED.PVR` unter `HEADHUNTER\TEXTURE\LIGHTMAPS\`, in dreizehn
 * Archiven. Deshalb ist der Ladeteil **jetzt** baubar und war es vorher
 * nicht: (536) hat den Lader gebaut.
 *
 * DREI DINGE, DIE NUR DAS DISASSEMBLAT SAGT
 *
 *   1. Die Reihenfolge ist Gruen, **Gelb**, Rot. Der alte Kommentar in
 *      `asb_api.c` nannte "VR_Green/VR_Red/VR_Yellow" -- die mittleren
 *      zwei vertauscht.
 *   2. `rec[3] = rec[2]`: der vierte Platz ist eine **Kopie von Rot**.
 *      Ob ein vierter Zustand Rot mitbenutzt oder ob da eine Zeile
 *      danebengegriffen hat, sagt der Code nicht. Hier steht die Kopie,
 *      nicht ihre Deutung.
 *   3. Das Tor ist **Spielmodus 6**, also MOTORBIKE. Waehrend der Fahrt
 *      werden die Leuchten nicht angelegt; die Fahrpruefung richtet sie
 *      vorher ein.
 *
 * WAS DAS NICHT IST. Der Zeichenweg fehlt -- `_DAT_8c150e44` haelt drei
 * Lightmap-Indizes, und wer sie auf den Bildschirm bringt, steht in den
 * Menue-Widget-Funktionen. Was hier steht, ist das Anlegen.
 */
#ifndef HH_VR_STATUS_H
#define HH_VR_STATUS_H

/* Die drei Namen, in der Reihenfolge des ROMs (0x8c13be5c/68/74). */
#define VR_STATUS_GREEN  "VR_Green"
#define VR_STATUS_YELLOW "VR_Yellow"
#define VR_STATUS_RED    "VR_Red"

/* Spielmodus, bei dem Modus 4 gar nichts tut. */
#define VR_STATUS_BLOCKED_MODE 6      /* MOTORBIKE */

enum { VR_ICON_GREEN = 0, VR_ICON_YELLOW, VR_ICON_RED, VR_ICON_SPARE,
       VR_ICON_COUNT };

/* `API[536]` Modus 4. `game_mode` ist der Wert von `FUN_8c073980()`.
 * Rueckgabe: 1 wenn der Satz in diesem Aufruf entstanden ist, 0 wenn er
 * schon stand oder der Spielmodus ihn verbot -- der DC unterscheidet die
 * zwei Faelle nicht, dieser Port meldet sie im Log getrennt. */
int vr_status_setup(int game_mode);

/* Der 16-Byte-Satz bei `_DAT_8c150e44`, oder NULL solange keiner steht. */
const int *vr_status_icons(void);
int        vr_status_ready(void);

/* Levelwechsel: `_DAT_8c150e44` faellt mit der Arena weg. */
void vr_status_reset(void);

/* HH_VR_TEST=1 */
void vr_status_selftest(void);

#endif /* HH_VR_STATUS_H */

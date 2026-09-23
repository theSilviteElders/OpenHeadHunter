/* interaction_mode.h -- die blockierenden Interaktionsmodi, ASB API[469]..[478].
 *
 * Fuenf Oberflaechen haengen hier zusammen: der Ja/Nein-Bestaetigungsdialog
 * ([469]/[470]), eine zweite Dialogvariante ([472]), das vierstellige
 * PIN-Tastenfeld ([473]/[474]/[475]), die Schlagflaeche ([476]) und der
 * generische "Sondermodus" ([477]/[478]).
 *
 * ---------------------------------------------------------------------
 * Die Modustabelle -- das Stueck, das bisher fehlte
 * ---------------------------------------------------------------------
 * `game_mode_set()` (FUN_8c073870) ist nicht nur ein Register. Nach dem
 * Speichern des Moduswerts liest sie eine Tabelle bei **0x8c14b4a8**,
 * Schrittweite 12, und installiert daraus drei Dinge:
 *
 *      +0x00  u32   Flaggenwort        -> 0x8c14b498
 *      +0x04  fnptr Bildruecklauf A    -> 0x8c14b490
 *      +0x08  fnptr Bildruecklauf B    -> 0x8c14b494
 *
 * Aus dem ROM ausgelesen (Modus 0..19):
 *
 *      Modus  Flaggen   Rueckruf A   Rueckruf B
 *          1  0x021f    8c0f06f8     8c0f0af4
 *          2  0x0280    8c04e414     8c08a134
 *          4  0x0041    8c09e88a     --
 *          8  0x0241    8c0c8490     --
 *          9  0x025f    8c08e834     --      <- Sondermodus/Tastenfeld
 *         10  0x021f    8c0a8740     --
 *         11  0x0259    8c080a84     --      <- Bestaetigungsdialog
 *         15  0x0247    --           8c0a711c
 *         16  0x025f    --           8c092726
 *         17  0x0a67    8c073a06     --
 *         18  0x0827    8c073b10     --
 *      0/5/6/7 tragen 0xffff und keine Rueckrufe (unbelegte Zeilen).
 *
 * Und **das** erklaert die verschachtelte Schleife FUN_8c04efe0: sie ruft
 * pro Bild `(*0x8c14b490)()` bzw. `(*0x8c14b494)()` auf und benutzt deren
 * **Rueckgabewert als Schleifenbedingung**. Modus 11s Rueckruf FUN_8c080a84
 * liest die Pad-Achsen 7/8 (Auswahl links/rechts), 11/12 (dasselbe ueber das
 * Steuerkreuz) und 2 (Bestaetigen); bei Bestaetigen spielt er Klang 2 ab und
 * gibt **0** zurueck -- sonst 1. `FUN_8c04efe0(0)` laeuft also genau so
 * lange, wie der Modus des aktuellen Bildschirms sagt "ich bin noch da".
 *
 * Das ist keine unnachbaubare Verschachtelung, sondern ein Modalzustand mit
 * einem Bildruecklauf. Dieser Port baut ihn als solchen nach: der aufrufende
 * Skript wird ueber `asb_script_is_blocked()` angehalten (derselbe Haken, den
 * die Meldungsbox schon benutzt), das Bild laeuft weiter, und wenn der
 * Ruecklauf fertig ist, wird das Ergebnis in den bereits reservierten
 * Stapelplatz des Skripts nachgetragen. Der einzige bewusste Unterschied zur
 * DC: dort steht die *ganze* Maschine still, hier nur das eine Skript.
 *
 * ---------------------------------------------------------------------
 * Was die vier Einstiegsfunktionen wirklich tun
 * ---------------------------------------------------------------------
 * FUN_8c0809ec  (API[470], Bestaetigungsdialog):
 *      0x8c243e24 = 1            <- Vorgabeantwort, also "Ja"
 *      0x8c243e2c = 1
 *      strcpy(0x8c243ddc, str_a) <- der Meldungstext
 *      0x8c243e1c = localize(str_b)
 *      0x8c243e20 = localize(*0x8c24766c)
 *      gerettet = get_mode(); set_mode(11); FUN_8c04efe0(0); set_mode(gerettet)
 *      return *0x8c243e24
 *   Fasst den Spielerschalter NICHT an.
 *
 * FUN_8c07f5bc  (API[472], zweite Dialogvariante):
 *      0x8c243ce4 = 0; 0x8c243ce0 = 1; 0x8c243cec = 1
 *      0x8c243d04 = p3
 *      0x8c243ce0 = p4          <- das 4. Argument ist die Vorgabeantwort
 *      0x8c24613c = 0
 *      strcpy(0x8c243c98, p1); 0x8c243cd8 = *0x8c2e3080
 *      0x8c243cdc = localize(*0x8c24766c)
 *      Spielerschalter = 0
 *      gerettet = get_mode(); set_mode(9); FUN_8c04efe0(0); set_mode(gerettet)
 *      return *0x8c243ce0
 *
 * FUN_8c080e58  (API[474], PIN-Tastenfeld) -- hier war das alte Etikett
 * "run_enter_code_keypad(a,b,c,d)" zu schwach: die vier Argumente sind der
 * **erwartete Code**, und der Rueckgabewert ist "stimmt ueberein":
 *      0x8c243e98/9c/a0/a4 = die vier erwarteten Ziffern
 *      memset(0x8c243eb8, 0, 8)          <- der Anzeigepuffer
 *      0x8c243e8c = 2; 0x8c243e90 = 2; 0x8c243ec8 = 1; 0x8c24613c = 1
 *      strcpy(0x8c243e44, "font_big"); 0x8c243e84 = localize("ENTER CODE:")
 *      sprintf(0x8c243eb8, "_")
 *      Spielerschalter = 0; 0x8c243ec0 = get_mode(); set_mode(9)
 *      viermal: FUN_8c04efe0(0); wenn *0x8c243e90 == -1 -> return 0;
 *               Ziffer = FUN_8c080d18(); sprintf(Puffer, naechstes Format, ...)
 *      wenn alle vier Ziffern den Argumenten gleichen -> Ergebnis 1
 *      FUN_8c04efe0(0) ein letztes Mal, dann return Ergebnis
 *   Die Formatkette steht bei 0x8c13ac24 und ist die Quelle fuer die
 *   Stellenzahl: "_", "%d_", "%d%d_", "%d%d%d_", "%d%d%d%d" -- vier Ziffern
 *   mit nachlaufendem Unterstrich als Schreibmarke. Danebenliegend
 *   "tendigit_select"/"tendigit_key" (die Widgetnamen), "font_big" und
 *   "ENTER CODE:".
 *
 * FUN_8c07fe70  (API[477], Sondermodus betreten):
 *      0x8c243d78 = 1; 0x8c24613c = 2; 0x8c243d6c = 0; 0x8c243d68 = 0
 *      strcpy(0x8c243d18, target_ref)
 *      0x8c243d58 = localize(resource_ref)
 *      0x8c243d5c = localize(*0x8c24766c)
 *      Spielerschalter = 0
 *      0x8c243d70 = get_mode(); set_mode(9); FUN_8c04efe0(0); return 1
 *   **Korrektur** einer frueheren Notiz dieser Sitzung: diese Funktion
 *   blockiert sehr wohl (`FUN_8c04efe0(0)` bei 0x8c07fece). Sie stellt den
 *   Modus nur nicht selbst zurueck -- das macht API[478].
 *
 * FUN_8c07ff24 (API[478]) und FUN_8c081146 (API[475]) sind die Gegenstuecke:
 * `set_mode(*0x8c243d70)` bzw. `set_mode(*0x8c243ec0)`, dann Spielerschalter
 * = 1. Weil der Einstieg blockiert, **beendet** ein solcher Ausstieg hier den
 * laufenden Modalzustand -- genau das, was auf der DC passiert, wenn der
 * Ruecklauf des Modus daraufhin 0 meldet.
 *
 * ---------------------------------------------------------------------
 * Eingabe
 * ---------------------------------------------------------------------
 * Die Tastenzuordnung ist eine Portentscheidung, kein ROM-Befund -- die DC
 * liest Pad-Achsen, die es hier so nicht gibt. Sie steht bei
 * `interaction_mode_tick()` in der .c und ist dort als solche markiert.
 *
 * Damit ein kopfloser Lauf ohne Eingabe nicht ewig haengt, loest ein
 * Wachhund den Modalzustand nach `HH_IMODE_AUTO` Bildern (Vorgabe 600) mit
 * der Vorgabeantwort der DC auf. `HH_IMODE_ANSWER` erzwingt eine Antwort --
 * beides existiert, damit eine Messung einen Kontrollarm hat.
 */

#ifndef INTERACTION_MODE_H
#define INTERACTION_MODE_H

struct asb_script;

/* Die Modustabelle bei 0x8c14b4a8. `flags` ist das Wort, das die DC nach
 * 0x8c14b498 legt; `has_tick` sagt, ob die Zeile ueberhaupt einen Ruecklauf
 * traegt. Beides ist aus dem ROM ausgelesen, nicht geraten. */
#define IMODE_TABLE_ROWS 20
unsigned interaction_mode_flags(int mode);
int      interaction_mode_has_tick(int mode);

/* Welcher Modalzustand laeuft gerade (0 = keiner). */
#define IMODAL_NONE     0
#define IMODAL_CONFIRM  1   /* API[470], Modus 11 */
#define IMODAL_CONFIRM2 2   /* API[472], Modus 9  */
#define IMODAL_KEYPAD   3   /* API[474], Modus 9  */
#define IMODAL_SPECIAL  4   /* API[477], Modus 9  */
#define IMODAL_ELEVATOR 5   /* API[471], Modus 9  */
int interaction_mode_active(void);

/* Die vier Einstiege. Jeder reserviert den Ergebnisplatz auf dem Stapel des
 * Skripts, haelt das Skript an und kehrt sofort zurueck; das Ergebnis wird
 * beim Aufloesen nachgetragen. Rueckgabe 1, wenn der Modalzustand startete. */
int  imode_confirm_begin(struct asb_script *s, const char *msg,
                         const char *prompt_ref);
int  imode_confirm2_begin(struct asb_script *s, const char *msg,
                          const char *second_ref, int p3, int default_answer);
int  imode_keypad_begin(struct asb_script *s, int d0, int d1, int d2, int d3);
int  imode_special_begin(struct asb_script *s, const char *target_ref,
                         const char *resource_ref);

/* API[478] / API[475]: Modus zuruecksetzen, Spieler wieder freigeben --
 * und einen laufenden Sondermodus bzw. eine laufende PIN-Eingabe beenden. */
void imode_exit_special(void);
void imode_exit_pin(void);

/* API[469] / API[471] / API[473] / API[476]: die parameterlosen Aufbauten.
 * Sie legen die Beschriftungen an, starten aber keinen Modalzustand -- auf
 * der DC baut jede von ihnen nur ihre Widgets. */
void imode_build_confirm_widgets(void);   /* [469] FUN_8c08055c */
void imode_build_elevator_widgets(void);  /* [471] FUN_8c07f470 */

/* (740) API[471] ist die AUSNAHME unter den parameterlosen Aufbauten: sein
 * Skript haelt sich selbst an. Im `_AS`-Skript steht
 * `CALL_API 471; YIELD`, und die Sprungtabelle sagt, dass der Block
 * dahinter **Ereignis 6** ist (S48_HQ_2_AS: `event 6 -> instr 190`,
 * S48_HQ_3_AS: `event 6 -> instr 142`) -- die gewaehlte Etage ist dessen
 * Argument 0. Dieses Modal reserviert also KEINEN Stapelplatz und haelt
 * kein Skript an; es waehlt 1..4 und feuert beim Bestaetigen
 * `asb_dispatch_level_event(6, etage, 0)`. Siehe todo.md (739). */
int  imode_elevator_begin(void);
/* Die gerade gewaehlte Etage, 1..4. */
int  imode_elevator_floor(void);
void imode_build_keypad_widgets(void);    /* [473] FUN_8c080d58 */
void imode_build_punch_widgets(void);     /* [476] FUN_8c07fabc */

/* Der Blockierungshaken -- aus asb_api.c's asb_script_is_blocked() heraus. */
int  interaction_mode_blocks(const struct asb_script *s);

/* Ein Bild des laufenden Modalzustands. Aus asb_manager_execute_all(). */
void interaction_mode_tick(void);
void interaction_mode_reset(void);

/* Ablesbarer Zustand -- fuer eine Zeichenschicht und fuer Messungen. */
const char *imode_message(void);     /* der Meldungstext, "" wenn keiner */
const char *imode_display(void);     /* der Anzeigepuffer des Tastenfelds */
int         imode_answer(void);      /* die aktuell gewaehlte Antwort */
/* Setzt die Antwort ohne den Modalzustand zu beenden -- die DC tut das aus
 * ihrem Ruecklauf heraus (FUN_8c080a84 schreibt 0x8c243e24 bei jedem
 * Achsenausschlag). Fuer Messungen und fuer eine Zeichenschicht, die die
 * Auswahl vorfuehren will. */
void        imode_force_answer(int a);
int         imode_keypad_position(void);
/* 0..9 -- auf welcher Taste des 3x4-Gitters der Zeiger steht. */
int         imode_keypad_key(void);
int         imode_saved_mode(void);
unsigned long imode_resolved_count(void);

void interaction_mode_dump(const char *why);

#endif /* INTERACTION_MODE_H */

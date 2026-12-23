/* interaction_mode.c -- ASB API[469]..[478]. Siehe interaction_mode.h fuer
 * die ROM-Grundlage; hier steht nur, was der Port daraus macht. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "locale.h"
#include "interaction_mode.h"
#include "asb_level.h"
#include "interaction_ui.h"
#include "asb_vm.h"
#include "game_mode.h"
#include "player_control.h"
#include "kamui2.h"
#include "punch_grid.h"
#include "positional_audio.h"
#include <SDL2/SDL.h>

/* ------------------------------------------------------------------ */
/* Die Modustabelle, 0x8c14b4a8, Schrittweite 12                       */
/* ------------------------------------------------------------------ */

/* Wortwoertlich aus dem ROM ausgelesen. Die Rueckrufadressen stehen als
 * Kommentar dabei, weil sie der Beleg sind, dass diese Zeilen echt sind:
 * Modus 10 traegt 0x8c0a8740, und genau diese Funktion hat ui_text.c
 * unabhaengig von hier als "die Meldungsbox-Ruecklaufschleife" belegt. Zwei
 * Wege, dieselbe Adresse -- das ist der Kontrollpunkt fuer die Tabelle. */
static const struct { unsigned flags; unsigned tick_a, tick_b; } g_mode_rows[IMODE_TABLE_ROWS] = {
    { 0x0000ffff, 0x00000000, 0x00000000 },  /*  0  unbelegt          */
    { 0x0000021f, 0x8c0f06f8, 0x8c0f0af4 },  /*  1  MAINMENU          */
    { 0x00000280, 0x8c04e414, 0x8c08a134 },  /*  2                    */
    { 0x00000201, 0x00000000, 0x00000000 },  /*  3  VRMENU            */
    { 0x00000041, 0x8c09e88a, 0x00000000 },  /*  4                    */
    { 0x0000ffff, 0x00000000, 0x00000000 },  /*  5  zu Fuss           */
    { 0x0000ffff, 0x00000000, 0x00000000 },  /*  6  Motorrad          */
    { 0x0000ffff, 0x00000000, 0x00000000 },  /*  7                    */
    { 0x00000241, 0x8c0c8490, 0x00000000 },  /*  8                    */
    { 0x0000025f, 0x8c08e834, 0x00000000 },  /*  9  Sondermodus/PIN   */
    { 0x0000021f, 0x8c0a8740, 0x00000000 },  /* 10  Meldungsbox       */
    { 0x00000259, 0x8c080a84, 0x00000000 },  /* 11  Bestaetigung      */
    { 0x00000000, 0x00000000, 0x00000000 },  /* 12                    */
    { 0x00000000, 0x00000000, 0x00000000 },  /* 13  Wechsel geparkt   */
    { 0x00000a3f, 0x00000000, 0x00000000 },  /* 14                    */
    { 0x00000247, 0x00000000, 0x8c0a711c },  /* 15                    */
    { 0x0000025f, 0x00000000, 0x8c092726 },  /* 16                    */
    { 0x00000a67, 0x8c073a06, 0x00000000 },  /* 17                    */
    { 0x00000827, 0x8c073b10, 0x00000000 },  /* 18                    */
    { 0x00000247, 0x00000000, 0x00000000 },  /* 19                    */
};

unsigned interaction_mode_flags(int mode)
{
    if (mode < 0 || mode >= IMODE_TABLE_ROWS) return 0;
    return g_mode_rows[mode].flags;
}

int interaction_mode_has_tick(int mode)
{
    if (mode < 0 || mode >= IMODE_TABLE_ROWS) return 0;
    return g_mode_rows[mode].tick_a != 0 || g_mode_rows[mode].tick_b != 0;
}

/* ------------------------------------------------------------------ */
/* Modalzustand                                                        */
/* ------------------------------------------------------------------ */

#define IMODE_KEYPAD_DIGITS 4

static struct {
    int   kind;                /* IMODAL_*                              */
    int   saved_mode;          /* 0x8c243d70 / 0x8c243ec0 / der Lokale  */
    int   mode_handle;         /* (854) Griff auf dem Modusstapel        */
    int   answer;              /* 0x8c243e24 bzw. 0x8c243ce0            */
    char  message[128];        /* 0x8c243ddc / 0x8c243c98 / 0x8c243d18  */
    char  prompt[64];
    /* Tastenfeld */
    int   expect[IMODE_KEYPAD_DIGITS];
    int   digit[IMODE_KEYPAD_DIGITS];
    int   pos;
    int   key;                 /* 0..9, der Zeiger auf dem Tastenfeld */
    int   floors;              /* 0x8c243d04: wie viele Aufzugstasten   */
    char  display[16];         /* 0x8c243eb8, dort 8 Byte               */
    /* der angehaltene Aufrufer */
    asb_script_t *waiter;
    int   slot;                /* Stapelplatz des reservierten Ergebnisses */
    /* Eingabeflanken */
    int   prev_confirm, prev_cancel, prev_digit;
    long  frames;
    /* Stanzgitter (Sondermodus, 0x8c24613c == 2) */
    int   px, py;              /* 0x8c243d68 / 0x8c243d6c, y == 4 = START */
    int   wait;                /* 0x8c243d64, Wartebilder nach einer Eingabe */
    int   dwait;               /* 0x8c14b708/0x8c14b714: Sperre des Kreuzes */
} g_m;

static long  g_auto_frames = -1;   /* HH_IMODE_AUTO, 0 = kein Wachhund */
static int   g_force_answer = -2;  /* HH_IMODE_ANSWER, -2 = unbenutzt  */
static unsigned long g_resolved = 0;

int interaction_mode_active(void) { return g_m.kind; }

/* Die Formatkette bei 0x8c13ac24 -- sie ist der Beleg fuer vier Stellen. */
static const char *KEYPAD_FMT[IMODE_KEYPAD_DIGITS + 1] = {
    "_", "%d_", "%d%d_", "%d%d%d_", "%d%d%d%d"
};

static void keypad_render(void)
{
    switch (g_m.pos) {
    case 0: snprintf(g_m.display, sizeof(g_m.display), KEYPAD_FMT[0]); break;
    case 1: snprintf(g_m.display, sizeof(g_m.display), KEYPAD_FMT[1],
                     g_m.digit[0]); break;
    case 2: snprintf(g_m.display, sizeof(g_m.display), KEYPAD_FMT[2],
                     g_m.digit[0], g_m.digit[1]); break;
    case 3: snprintf(g_m.display, sizeof(g_m.display), KEYPAD_FMT[3],
                     g_m.digit[0], g_m.digit[1], g_m.digit[2]); break;
    default: snprintf(g_m.display, sizeof(g_m.display), KEYPAD_FMT[4],
                      g_m.digit[0], g_m.digit[1], g_m.digit[2], g_m.digit[3]);
        break;
    }
}

/* Ergebnisplatz reservieren und das Skript anhalten.
 *
 * Der Platz wird jetzt geschoben und beim Aufloesen ueberschrieben. Das geht,
 * weil ein angehaltenes Skript keine Anweisung ausfuehrt: der Stapel bleibt
 * unter ihm unveraendert stehen. `sleep_remaining = 1` sorgt dafuer, dass die
 * VM noch in diesem Bild hinter dem CALL_API stehenbleibt (asb_vm.c setzt
 * dann pc += 8 und kehrt zurueck); ab dem naechsten Bild greift der
 * Blockierungshaken. */
/* (742) Der Blockierungshaken der VM wird von `asb_api.c` nur DANN gesetzt,
 * wenn eine Meldungsbox, eine Fokusfolge oder ein Film anfaengt -- und ein
 * Modalzustand gehoert zu keiner der drei Gruppen. Faengt in einem Level
 * also ein Modal an, bevor dort je eine Meldungsbox lief, ist der Haken noch
 * gar nicht registriert: `asb_script_execute()` fragt ihn nicht, die Prueflung
 * hinter `CALL_API` im laufenden Handler auch nicht, und das Skript LAEUFT
 * MIT DEM PLATZHALTER WEITER. Gemessen an S48_HQ_2: der Aufzug antwortete mit
 * dem Startstand, noch bevor die Wahl ueberhaupt getroffen war.
 *
 * Deshalb setzt dieses Modul seinen eigenen Haken und haengt den vorherigen
 * hinten an. `asb_api.c`s Fassung fragt `interaction_mode_blocks()` selbst
 * ab, also geht nichts verloren, wenn sie spaeter wieder obenauf kommt --
 * und eine Rekursion gibt es nicht, weil sie diese Huelle nie aufruft.
 * Die schwache Erklaerung haelt das Modul fuer sich allein uebersetzbar
 * (dieselbe Bauart wie `asb_enemy_stealth_attack` in hero_stealth.c). */
int asb_script_is_blocked_chain(struct asb_script *s) __attribute__((weak));

static int imode_block_fn(asb_script_t *s)
{
    if (interaction_mode_blocks(s)) return 1;
    return asb_script_is_blocked_chain ? asb_script_is_blocked_chain(s) : 0;
}

static void modal_park(asb_script_t *s, int placeholder)
{
    g_m.waiter = s;
    g_m.slot   = -1;
    if (s) {
        asb_push_int(s, placeholder);
        g_m.slot = s->stack_top - 1;
        s->sleep_remaining = 1;
        asb_set_script_block_fn(imode_block_fn);
    }
}

static void modal_finish(int answer, const char *why)
{
    if (!g_m.kind) return;

    g_m.answer = answer;
    if (g_m.waiter && g_m.slot >= 0 && g_m.slot < g_m.waiter->stack_top)
        g_m.waiter->stack[g_m.slot] = (uint64_t)(uint32_t)answer;

    /* (854) ueber den Modusstapel (game_mode.h): endete waehrend des Modals
     * die API[426]-Wartezeit eines anderen Skripts, haette das direkte
     * Zuruecksetzen auf den gemerkten Modus 0x11 diesen fuer immer stehen
     * lassen -- ohne Pausenmenue und ohne Zonen. */
    game_mode_pop(g_m.mode_handle);
    g_m.mode_handle = 0;
    if (g_m.kind != IMODAL_CONFIRM) { /* [470] fasst den Schalter nie an */
        player_control_set(1); asb_hero_show(1);
    }

    fprintf(stderr, "[imode] fertig: Art=%d Antwort=%d Modus zurueck auf %d "
                    "nach %ld Bildern (%s)\n",
            g_m.kind, answer, g_m.saved_mode, g_m.frames, why ? why : "");

    g_m.kind   = IMODAL_NONE;
    g_m.waiter = NULL;
    g_m.slot   = -1;
    g_resolved++;
}

/* ------------------------------------------------------------------ */
/* Die vier Einstiege                                                  */
/* ------------------------------------------------------------------ */

static int modal_begin(int kind, int mode, int default_answer, int take_player)
{
    if (g_m.kind) {
        fprintf(stderr, "[imode] Art=%d abgelehnt -- Art=%d laeuft schon\n",
                kind, g_m.kind);
        return 0;
    }
    memset(&g_m, 0, sizeof(g_m));
    /* -1, NICHT 0: `in_digit()` meldet "keine Taste" als -1, und die
     * Flankenerkennung fragt `prev_digit < 0`. Mit dem memset-Wert 0 sah der
     * erste Bilddurchlauf so aus, als laege bereits die Taste "0" an -- die
     * ERSTE eingetippte Ziffer fiel dadurch still weg. Am Bild nicht zu
     * sehen; erst der Durchlauf "1.9.8.4." zeigte, dass die Anzeige bei
     * "9_" beginnt statt bei "1_". */
    g_m.prev_digit = -1;
    g_m.key        = 5;      /* 0x8c080eac..0x8c080eb6: Spalte 2, Zeile 2 */
    g_m.kind       = kind;
    g_m.answer     = default_answer;
    g_m.saved_mode = game_mode_get();
    if (take_player) { player_control_set(0); asb_hero_show(0); }   /* (1729) FUN_8c07f5bc/7fe70/80e58 */
    g_m.mode_handle = game_mode_push(mode);
    return 1;
}

int imode_confirm_begin(asb_script_t *s, const char *msg, const char *prompt_ref)
{
    /* FUN_8c0809ec: Vorgabeantwort 1, Modus 11, Spielerschalter unberuehrt. */
    if (!modal_begin(IMODAL_CONFIRM, 11, 1, 0)) return 0;
    /* (1788) 0x8c243e1c = FUN_8c07b640(str_b): the question goes through the
     * string table; it used to stand in English between JA and NEIN. */
    snprintf(g_m.message, sizeof(g_m.message), "%s", msg ? locale_get(msg) : "");
    snprintf(g_m.prompt,  sizeof(g_m.prompt),  "%s", prompt_ref ? prompt_ref : "");
    modal_park(s, 1);
    fprintf(stderr, "[imode] Bestaetigung: \"%s\" (Vorgabe=1, Modus 11, "
                    "gerettet=%d)\n", g_m.message, g_m.saved_mode);
    return 1;
}

int imode_elevator_begin(asb_script_t *s, const char *font,
                         const char *prompt, int floors, int current)
{
    /* FUN_8c07f5bc: Modus 9, Spielerschalter aus, das VIERTE Argument ist
     * Startstand und Rueckgabe zugleich (0x8c243ce0). Das dritte ist die
     * Zahl der gezeichneten Tasten (0x8c243d04, Zaehlgrenze der Schleife
     * in FUN_8c07f688) -- im Korpus 3 (HQ) oder 2 (Kaufhaus), nie 4,
     * obwohl der Widgetsatz vier Tasten haelt. */
    if (floors < 1) floors = 1;
    if (floors > IMODE_ELEV_MAX_FLOORS) floors = IMODE_ELEV_MAX_FLOORS;
    if (current < 1 || current > floors) current = 1;
    if (!modal_begin(IMODAL_ELEVATOR, 9, current, 1)) return 0;
    g_m.floors = floors;
    snprintf(g_m.message, sizeof(g_m.message), "%s", prompt ? locale_get(prompt) : "");
    snprintf(g_m.prompt,  sizeof(g_m.prompt),  "%s", font ? font : "");
    modal_park(s, current);
    fprintf(stderr, "[imode] Aufzug: \"%s\" in %s, %d Etagen, Start %d, "
                    "Modus 9, gerettet=%d\n",
            g_m.message, g_m.prompt, floors, current, g_m.saved_mode);
    return 1;
}

int imode_keypad_begin(asb_script_t *s, int d0, int d1, int d2, int d3)
{
    /* FUN_8c080e58: die vier Argumente sind der ERWARTETE Code, der
     * Rueckgabewert ist "stimmt ueberein". Vorgabe 0 = nicht getroffen. */
    if (!modal_begin(IMODAL_KEYPAD, 9, 0, 1)) return 0;
    g_m.expect[0] = d0; g_m.expect[1] = d1;
    g_m.expect[2] = d2; g_m.expect[3] = d3;
    snprintf(g_m.prompt, sizeof(g_m.prompt), "%s", "ENTER CODE:");
    keypad_render();
    modal_park(s, 0);
    fprintf(stderr, "[imode] Tastenfeld: erwartet %d%d%d%d, Anzeige \"%s\", "
                    "Modus 9, gerettet=%d\n",
            d0, d1, d2, d3, g_m.display, g_m.saved_mode);
    return 1;
}

int imode_elevator_floor(void)  { return g_m.answer; }
int imode_elevator_floors(void) { return g_m.floors ? g_m.floors : 1; }

int imode_special_begin(asb_script_t *s, const char *target_ref,
                        const char *resource_ref)
{
    /* FUN_8c07fe70: blockiert und gibt IMMER 1 zurueck. Beendet wird der
     * Modus von aussen -- API[478]. */
    if (!modal_begin(IMODAL_SPECIAL, 9, 1, 1)) return 0;
    g_m.px = 0; g_m.py = 0;    /* 0x8c243d68 = 0x8c243d6c = 0 */
    snprintf(g_m.message, sizeof(g_m.message), "%s", target_ref ? target_ref : "");
    snprintf(g_m.prompt,  sizeof(g_m.prompt),  "%s", resource_ref ? resource_ref : "");
    modal_park(s, 1);
    fprintf(stderr, "[imode] Sondermodus: Ziel=\"%s\" Mittel=\"%s\" "
                    "(Modus 9, gerettet=%d)\n",
            g_m.message, g_m.prompt, g_m.saved_mode);
    return 1;
}

void imode_exit_special(void)
{
    if (g_m.kind == IMODAL_SPECIAL) { modal_finish(1, "API[478]"); return; }
    /* Kein Sondermodus offen: dann tut die DC trotzdem beides -- Modus aus
     * 0x8c243d70 zuruecksetzen und den Spieler freigeben. (854) Der Port
     * hat den Modus beim Ende des Modals schon ueber den Stapel
     * zurueckgenommen; ein zweites direktes Setzen wuerde einen Modus 0x11
     * ueberschreiben, den gerade ein anderes wartendes Skript haelt. Also
     * nur, wenn noch Modus 9 steht. */
    if (game_mode_get() == 9) game_mode_set(g_m.saved_mode);
    player_control_set(1); asb_hero_show(1);
    fprintf(stderr, "[imode] API[478] ohne offenen Sondermodus -- Modus %d, "
                    "Spieler frei\n", g_m.saved_mode);
}

void imode_exit_pin(void)
{
    if (g_m.kind == IMODAL_KEYPAD) { modal_finish(g_m.answer, "API[475]"); return; }
    if (game_mode_get() == 9) game_mode_set(g_m.saved_mode);   /* (854) wie oben */
    player_control_set(1); asb_hero_show(1);
    fprintf(stderr, "[imode] API[475] ohne offene PIN-Eingabe -- Modus %d, "
                    "Spieler frei\n", g_m.saved_mode);
}

/* Die parameterlosen Aufbauten. Auf der DC legt jede nur ihre Widgets an;
 * dieser Port hat die Widgetschicht nicht, also bleibt hier die Nennung der
 * Namen aus dem ROM -- sie ist der einzige Teil, der ohne diese Schicht
 * ueberhaupt etwas bedeutet. */
static void build_note(const char *what, const char *names)
{
    fprintf(stderr, "[imode] Aufbau %s: %s\n", what, names);
}
void imode_build_confirm_widgets(void)
{
    build_note("Bestaetigung", "OBJECT\\INTERFACE\\SELECTION\\SELECT_*");
    interaction_ui_build(IMODAL_CONFIRM);
}
void imode_build_keypad_widgets(void)
{
    build_note("Tastenfeld", "OBJECT\\INTERFACE\\TENDIGIT\\TENDIGIT_*");
    interaction_ui_build(IMODAL_KEYPAD);
}
/* Aufzug und Schlagflaeche haben eigene Raetselzustaende, die dieser Port
 * nicht fuehrt -- die Dateien sind lokalisiert (siehe interaction_ui.h),
 * aber ohne den Zustand gaebe es nichts zu zeichnen. Darum bleibt es hier
 * bei der Nennung. */
void imode_build_elevator_widgets(void) { build_note("Aufzug", "OBJECT\\INTERFACE\\ELEVATOR\\ELEVATOR_BACK/_SELECT/_KEY_1..4"); }
void imode_build_punch_widgets(void)
{
    build_note("Schlagflaeche", "OBJECT\\INTERFACE\\PUNCH\\PUNCH_BACK/_EMPTY/_SELECT/_START_*/_FULL01..16");
    interaction_ui_build(IMODAL_SPECIAL);   /* (848) */
}

/* ------------------------------------------------------------------ */
/* Blockierung + Bildruecklauf                                         */
/* ------------------------------------------------------------------ */

int interaction_mode_blocks(const asb_script_t *s)
{
    return g_m.kind && g_m.waiter && s == g_m.waiter;
}

/* PORTENTSCHEIDUNG, kein ROM-Befund. Die DC liest Pad-Achsen ueber
 * FUN_8c08d890(pad, n): n=7/8 die Auswahlachse, n=11/12 dasselbe ueber das
 * Steuerkreuz, n=2 die Bestaetigung. Welche physische Taste welcher Index
 * ist, steht nirgends im ROM, also nimmt dieser Port -- wie ui_text.c fuer
 * die Meldungsbox -- jede uebliche Belegung an. */
/* NUR FUER MESSUNGEN, standardmaessig aus -- dieselbe Bauart wie
 * HH_PI_SCRIPT in puzzle_input.c. HH_IMODE_KEYS="ddc" spielt pro Bild ein
 * Zeichen ein: u/d/l/r Richtung, c bestaetigen, x abbrechen, 0-9 Ziffer,
 * '.' ein Bild Pause (noetig, sonst sieht die Flankenerkennung nichts).
 * Ohne die Variable ist der Haken vollstaendig aus. */
static const char *g_keys = NULL;
static int         g_keys_pos = -1;
static char        g_key_now = 0;

static void keys_step(void)
{
    if (g_keys_pos < 0) {
        const char *e = getenv("HH_IMODE_KEYS");
        g_keys = (e && e[0]) ? e : "";
        g_keys_pos = 0;
    }
    g_key_now = 0;
    if (!g_keys[0]) return;
    if (g_keys[g_keys_pos]) g_key_now = g_keys[g_keys_pos++];
}
static int scripted_key(char c) { return g_key_now == c; }

static int in_confirm(void)
{
    if (scripted_key('c')) return 1;
    if (g_input.keys[SDL_SCANCODE_RETURN] || g_input.keys[SDL_SCANCODE_KP_ENTER])
        return 1;
    if (g_input.gp_buttons & (1u << 0)) return 1;   /* A */
    return 0;
}
static int in_cancel(void)
{
    if (scripted_key('x')) return 1;
    if (g_input.keys[SDL_SCANCODE_ESCAPE]) return 1;
    if (g_input.gp_buttons & (1u << 1)) return 1;   /* B */
    return 0;
}
static int in_left(void)
{
    if (scripted_key('l')) return 1;
    return g_input.keys[SDL_SCANCODE_LEFT] || g_input.keys[SDL_SCANCODE_A]
        || g_input.gp_left_x < -0.5f;
}
static int in_up(void)
{
    if (scripted_key('u')) return 1;
    return g_input.keys[SDL_SCANCODE_UP] || g_input.keys[SDL_SCANCODE_W]
        || g_input.gp_left_y < -0.5f;
}
static int in_down(void)
{
    if (scripted_key('d')) return 1;
    return g_input.keys[SDL_SCANCODE_DOWN] || g_input.keys[SDL_SCANCODE_S]
        || g_input.gp_left_y > 0.5f;
}
static int in_right(void)
{
    if (scripted_key('r')) return 1;
    return g_input.keys[SDL_SCANCODE_RIGHT] || g_input.keys[SDL_SCANCODE_D]
        || g_input.gp_left_x > 0.5f;
}
/* 0..9 als Direkteingabe; -1 wenn keine Zifferntaste unten ist. */
static int in_digit(void)
{
    if (g_key_now >= '0' && g_key_now <= '9') return g_key_now - '0';
    static const int sc[10] = {
        SDL_SCANCODE_0, SDL_SCANCODE_1, SDL_SCANCODE_2, SDL_SCANCODE_3,
        SDL_SCANCODE_4, SDL_SCANCODE_5, SDL_SCANCODE_6, SDL_SCANCODE_7,
        SDL_SCANCODE_8, SDL_SCANCODE_9
    };
    static const int kp[10] = {
        SDL_SCANCODE_KP_0, SDL_SCANCODE_KP_1, SDL_SCANCODE_KP_2,
        SDL_SCANCODE_KP_3, SDL_SCANCODE_KP_4, SDL_SCANCODE_KP_5,
        SDL_SCANCODE_KP_6, SDL_SCANCODE_KP_7, SDL_SCANCODE_KP_8,
        SDL_SCANCODE_KP_9
    };
    for (int d = 0; d < 10; d++)
        if (g_input.keys[sc[d]] || g_input.keys[kp[d]]) return d;
    return -1;
}

static void env_once(void)
{
    if (g_auto_frames >= 0) return;
    const char *e = getenv("HH_IMODE_AUTO");
    g_auto_frames = (e && e[0]) ? strtol(e, NULL, 0) : 0;
    if (g_auto_frames < 0) g_auto_frames = 0;
    const char *a = getenv("HH_IMODE_ANSWER");
    if (a && a[0]) g_force_answer = (int)strtol(a, NULL, 0);
}

/* Die vier Menueklaenge der Gruppe 0x26 (`*0x8c24011c`), in derselben
 * Reihenfolge wie in licence_test.c/title_screen.c: 0 waagerecht,
 * 1 senkrecht, 2 OK, 3 Abbruch. */
static void punch_sound(int n)
{
    static const char *k[4] = { "Menu\\InputHorizontal", "Menu\\InputVertical",
                                "Menu\\InputOK", "Menu\\InputCancel" };
    if (n < 0 || n > 3) return;
    int h = pos_audio_emitter_start(k[n], 0, 0, 0, 0, 0, 1.0f, 0, 0);
    if (getenv("HH_IMODE_KEYS"))
        fprintf(stderr, "[imode] Klang %s -> %s (Antwort %d, Taste %d)\n", k[n],
                h >= 0 ? "spielt" : "kein Klang", g_m.answer, g_m.key);
}

/* Ein DC-Bild des Stanzraetsels -- `0x8c0800fc` (nicht in Ghidra), der
 * Fall 2 des Modus-9-Verteilers `0x8c08e834`. Rueckgabe 0 beendet die
 * verschachtelte Spielschleife `FUN_8c04efe0(0)`, in der API[477] wartet.
 *
 *   Wartezeit 0x8c243d64 > 0: nur herunterzaehlen und zeichnen.
 *   Analog (FUN_8c08d890 Achsen 8-7 und 9-10, Schwelle +-0,5): x und y in
 *     DEMSELBEN Bild, jede Bewegung setzt die Wartezeit 6. Klang 0 fuer x
 *     (nicht in der START-Zeile), 1 fuer y; am Rand kein Klang.
 *   Dann IMMER: steht der Zeiger in Zeile 4, ist x = 3 (START).
 *   Digital, ausschliessend in dieser Reihenfolge: 11 x-1, 12 x+1, 13 y-1,
 *     14 y+1 (Klaenge wie oben, Wartezeit 6); 2 = A: Klang 2, in Zeile 4
 *     Rueckgabe 0, sonst FUN_8c09b758(x, y) und Wartezeit 6; 3 = B:
 *     Klang 3, 0x8c2e1c1c = 0, 0x8c243d60 = 0, Rueckgabe 0.
 *   Danach Wartezeit - 1 -- auch im Bild, das sie eben gesetzt hat.
 *
 * Die Pegel sind PEGEL, keine Flanken: gehaltene Tasten wiederholen alle
 * sechs DC-Bilder. A und B beenden beide; API[477] gibt in jedem Fall 1
 * zurueck, ob geloest wurde, prueft das Skript danach mit API[427]. */
static int punch_step(float ax, float ay, int l, int r, int u, int d,
                      int a, int b)
{
    if (g_m.wait > 0) { g_m.wait--; return 1; }

    if (ax < -0.5f) {
        if (--g_m.px < 0) g_m.px = 0;
        else if (g_m.py != 4) punch_sound(0);
        g_m.wait = 6;
    } else if (ax > 0.5f) {
        if (++g_m.px > 3) g_m.px = 3;
        else if (g_m.py != 4) punch_sound(0);
        g_m.wait = 6;
    }
    if (ay < -0.5f) {
        if (--g_m.py < 0) g_m.py = 0; else punch_sound(1);
        g_m.wait = 6;
    } else if (ay > 0.5f) {
        if (++g_m.py > 4) g_m.py = 4; else punch_sound(1);
        g_m.wait = 6;
    }
    if (g_m.py == 4) g_m.px = 3;

    if (l) {
        if (--g_m.px < 0) g_m.px = 0;
        else if (g_m.py != 4) punch_sound(0);
        g_m.wait = 6;
    } else if (r) {
        if (++g_m.px > 3) g_m.px = 3;
        else if (g_m.py != 4) punch_sound(0);
        g_m.wait = 6;
    } else if (u) {
        if (--g_m.py < 0) g_m.py = 0; else punch_sound(1);
        g_m.wait = 6;
    } else if (d) {
        if (++g_m.py > 4) g_m.py = 4; else punch_sound(1);
        g_m.wait = 6;
    } else if (a) {
        punch_sound(2);
        if (g_m.py == 4) return 0;
        punch_grid_toggle(g_m.px, g_m.py);
        fprintf(stderr, "[imode] Stanze: (%d,%d) umgeschaltet, Gitter=0x%04x%s\n",
                g_m.px, g_m.py, (unsigned)punch_grid_value(),
                punch_grid_solved() ? " = LOESUNG" : "");
        g_m.wait = 6;
    } else if (b) {
        punch_sound(3);
        return 0;
    }
    g_m.wait--;
    return 1;
}

/* (1772) Ein DC-Bild der drei anderen Abfragen.  PEGEL, keine Flanken:
 * gehaltene Richtungen wiederholen; am Rand bleibt der Zeiger stehen, ohne
 * Klang.  st = Stick, kr = Kreuz/Tastatur: je -1, 0, +1.
 *
 * JA/NEIN FUN_8c080a84: links = 1 (JA), rechts = 0 (NEIN), Klang 0 nur beim
 *   Wechsel.  Keine Wiederholsperre fuer den Stick.
 * Aufzug 0x8c07f7a0: Stick -1/+1 mit Wartezeit 6, dann das Kreuz, sobald
 *   0x8c14b708 (3) abgelaufen ist; Grenzen 1..Etagen.  Oben/unten kennt die
 *   DC hier nicht, der Port nimmt sie dazu.
 * Tastenfeld 0x8c081280: Spalte 1..3, Zeile 1..4; links/rechts in Zeile 4
 *   fuehrt auf 7/9, der Weg in Zeile 4 auf die 0. */
static void confirm_set(int yes)
{
    if (g_m.answer == yes) return;
    g_m.answer = yes;
    punch_sound(0);
}

static void confirm_step(int st, int kr)
{
    int x = st ? st : kr;
    if (x) confirm_set(x < 0);
}

static void elevator_move(int d)
{
    int n = g_m.floors ? g_m.floors : 1, to = g_m.answer + d;
    g_m.dwait = 3;
    g_m.wait  = 6;
    if (to < 1 || to > n) return;
    g_m.answer = to;
    punch_sound(0);
}

static void elevator_step(int st, int kr)
{
    if (g_m.wait <= 0) {
        if (st) elevator_move(st);
        if (g_m.dwait != 0) g_m.dwait--;
        else if (kr)        elevator_move(kr);
    }
    g_m.wait--;
}

static void keypad_step(int x, int y)
{
    if (g_m.wait <= 0 && (x || y)) {
        int row = g_m.key == 0 ? 4 : (g_m.key - 1) / 3 + 1;
        int col = g_m.key == 0 ? 2 : (g_m.key - 1) % 3 + 1;
        if (x) {
            if (col + x >= 1 && col + x <= 3) { col += x; punch_sound(0); }
            if (row == 4 && col != 2) row = 3;
        }
        if (y) {
            if (row + y >= 1 && row + y <= 4) { row += y; punch_sound(1); }
            if (row == 4) col = 2;
        }
        g_m.key = row == 4 ? 0 : (row - 1) * 3 + col;
        g_m.wait = 6;
    }
    g_m.wait--;
}

void interaction_mode_tick(void)
{
    env_once();
    if (!g_m.kind) return;
    /* Erst hier, damit die Folge nicht schon in den Bildern vor dem ersten
     * Modalzustand verbraucht wird. */
    keys_step();
    g_m.frames++;

    int confirm = in_confirm(), cancel = in_cancel();
    int left = in_left(), right = in_right(), digit = in_digit();
    int up = in_up(), down = in_down();
    int c_edge = confirm && !g_m.prev_confirm;
    int x_edge = cancel  && !g_m.prev_cancel;
    int d_edge = digit >= 0 && g_m.prev_digit < 0;
    g_m.prev_confirm = confirm; g_m.prev_cancel = cancel;
    g_m.prev_digit = digit;

    /* (1772) Richtungen im 30-Hz-Takt der DC; eine eingespielte Taste auf
     * einem Bild ohne Takt bleibt fuer das naechste liegen */
    if (g_m.kind == IMODAL_CONFIRM || g_m.kind == IMODAL_ELEVATOR || g_m.kind == IMODAL_KEYPAD) {
        int n = asb_logic_steps();
        int sx = (g_input.gp_left_x > 0.5f) - (g_input.gp_left_x < -0.5f);
        int sy = (g_input.gp_left_y > 0.5f) - (g_input.gp_left_y < -0.5f);
        int kx = sx ? 0 : (right != 0) - (left != 0);
        int ky = sy ? 0 : (down != 0) - (up != 0);
        if (n <= 0 && (g_key_now == 'l' || g_key_now == 'r' || g_key_now == 'u' || g_key_now == 'd'))
            g_keys_pos--;
        for (int i = 0; i < n; i++) {
            if (g_m.kind == IMODAL_CONFIRM)       confirm_step(sx, kx);
            else if (g_m.kind == IMODAL_ELEVATOR) elevator_step(sx ? sx : -sy, kx ? kx : -ky);
            else                                  keypad_step(sx ? sx : kx, sy ? sy : ky);
        }
    }

    switch (g_m.kind) {
    case IMODAL_CONFIRM:
        /* FUN_8c080a84: die Auswahlachse schaltet zwischen zwei Antworten,
         * die Bestaetigungstaste beendet den Modus (Rueckgabe 0). */
        if (c_edge) { punch_sound(2); modal_finish(g_m.answer, "bestaetigt"); return; }
        /* (1772) 0x8c080c06..0x8c080c24: B = NEIN */
        if (x_edge) { punch_sound(3); modal_finish(0, "abgebrochen"); return; }
        break;

    case IMODAL_ELEVATOR: {
        /* HH_ELEVATOR_TEST="<Bilder>:<Etage>" -- kopflos gibt es keine
         * Eingabe, und ohne eine Wahl ist nicht zu sehen, welche Etage das
         * Skript zurueckbekommt. */
        static int te = -1, te_frames = 0, te_floor = 1;
        if (te < 0) {
            const char *e = getenv("HH_ELEVATOR_TEST");
            te = (e && sscanf(e, "%d:%d", &te_frames, &te_floor) == 2) ? 1 : 0;
        }
        int n = g_m.floors ? g_m.floors : 1;
        int pick = 0;
        if (te && g_m.frames >= te_frames) {
            g_m.answer = (te_floor < 1 || te_floor > n) ? 1 : te_floor;
            pick = 1;
        }
        /* (1772) 0x8c07f996..0x8c07f9b8: B gibt Etagenzahl + 1 zurueck,
         * einen Wert, den kein Skript behandelt -- es geschieht nichts. */
        if (digit >= 1 && digit <= n && d_edge) g_m.answer = digit;
        if (x_edge) { punch_sound(3); modal_finish(n + 1, "abgebrochen"); return; }
        if (c_edge || pick) {
            punch_sound(2);
            modal_finish(g_m.answer, pick ? "Testwahl" : "Etage gewaehlt");
            return;
        }
        break;
    }

    case IMODAL_KEYPAD: {
        /* FUN_8c080e58: pro Stelle ein Halt, Abbruch gibt 0. */
        if (x_edge) { punch_sound(3); modal_finish(0, "abgebrochen"); return; }

        /* Der Tastenzeiger. Die DC laeuft mit dem Pad ueber das 3x4-Gitter
         * und drueckt mit der Bestaetigungstaste -- die Zifferntasten unten
         * sind die Abkuerzung dieses Ports, nicht der Weg der DC. Gitter:
         *   1 2 3 / 4 5 6 / 7 8 9 / _ 0 _, Bewegung in keypad_step() */
        if (c_edge) digit = g_m.key, d_edge = 1;

        if (d_edge && g_m.pos < IMODE_KEYPAD_DIGITS) {
            punch_sound(2);
            g_m.digit[g_m.pos++] = digit;
            keypad_render();
            fprintf(stderr, "[imode] Tastenfeld: Stelle %d = %d, Anzeige "
                            "\"%s\"\n", g_m.pos - 1, digit, g_m.display);
            if (g_m.pos == IMODE_KEYPAD_DIGITS) {
                int ok = 1;
                for (int i = 0; i < IMODE_KEYPAD_DIGITS; i++)
                    if (g_m.digit[i] != g_m.expect[i]) ok = 0;
                modal_finish(ok, ok ? "Code stimmt" : "Code falsch");
                return;
            }
        }
        break;
    }

    case IMODAL_SPECIAL: {
        /* (848) FUN_8c07fe70 setzt 0x8c24613c = 2 -- API[477] ist IMMER das
         * Stanzraetsel. Ein Schritt je 30-Hz-Takt (asb_logic_steps(), hier
         * noch der Wert des vorigen Bildes, weil der Takt erst hinter
         * diesem Aufruf neu ausgezaehlt wird). Faellt eine eingespielte
         * Taste auf ein Bild ohne Takt, bleibt sie fuer das naechste
         * liegen -- sonst ginge sie bei 60 Hz jedes zweite Mal verloren.
         *
         * Analog = Stick, digital = Tastatur/Einspielung: die DC hat zwei
         * Wege (Achsen 7-10 und Knoepfe 11-14), der Port legt den Stick
         * auf den ersten und alles andere auf den zweiten. */
        int n = asb_logic_steps();
        if (n <= 0) {
            if (g_key_now) g_keys_pos--;
            break;
        }
        int kl = scripted_key('l') || g_input.keys[SDL_SCANCODE_LEFT]  || g_input.keys[SDL_SCANCODE_A];
        int kr = scripted_key('r') || g_input.keys[SDL_SCANCODE_RIGHT] || g_input.keys[SDL_SCANCODE_D];
        int ku = scripted_key('u') || g_input.keys[SDL_SCANCODE_UP]    || g_input.keys[SDL_SCANCODE_W];
        int kd = scripted_key('d') || g_input.keys[SDL_SCANCODE_DOWN]  || g_input.keys[SDL_SCANCODE_S];
        for (int i = 0; i < n; i++) {
            if (!punch_step(g_input.gp_left_x, g_input.gp_left_y,
                            kl, kr, ku, kd, confirm, cancel)) {
                modal_finish(1, cancel ? "Stanze: B" : "Stanze: START");
                return;
            }
        }
        break;
    }
    default: break;
    }

    /* NUR IM PORT, standardmaessig AUS. Die DC kennt keine Zeitgrenze: der
     * Modus bleibt, bis der Spieler antwortet. Ein kopfloser Lauf hat keinen
     * Spieler, also loest HH_IMODE_AUTO=<Bilder> ihn trotzdem auf -- mit der
     * Vorgabeantwort der DC, oder mit HH_IMODE_ANSWER. */
    if (g_auto_frames > 0 && g_m.frames >= g_auto_frames) {
        int a = (g_force_answer != -2) ? g_force_answer : g_m.answer;
        modal_finish(a, "Wachhund");
    }
}

void interaction_mode_reset(void)
{
    if (g_m.kind)
        fprintf(stderr, "[imode] Ruecksetzung bei laufender Art=%d\n", g_m.kind);
    if (g_m.mode_handle) game_mode_pop(g_m.mode_handle);
    memset(&g_m, 0, sizeof(g_m));
}

const char *imode_message(void)  { return g_m.message; }
const char *imode_display(void)  { return g_m.display; }
/* FUN_8c07fe70 kopiert sein ERSTES Argument nach 0x8c243d18, und der
 * Zeichner reicht genau das als Schriftnamen an FUN_8c0e8460 -- das zweite
 * Argument ist der Meldungsschluessel. Im Korpus: "Font_Estile" und
 * "Please enter key pattern.". */
const char *imode_special_font(void) { return g_m.message; }
const char *imode_special_text(void) { return g_m.prompt; }
void imode_punch_cursor(int *x, int *y)
{
    if (x) *x = g_m.px;
    if (y) *y = g_m.py;
}
int  imode_answer(void)          { return g_m.answer; }
void imode_force_answer(int a)   { if (g_m.kind) g_m.answer = a; }
int  imode_keypad_position(void) { return g_m.pos; }
int  imode_keypad_key(void)      { return g_m.key; }
int  imode_saved_mode(void)      { return g_m.saved_mode; }
unsigned long imode_resolved_count(void) { return g_resolved; }

void interaction_mode_dump(const char *why)
{
    fprintf(stderr, "[imode] %s -- Art=%d Antwort=%d Modus=%d gerettet=%d "
                    "Stelle=%d Anzeige=\"%s\" Bilder=%ld aufgeloest=%lu\n",
            why ? why : "", g_m.kind, g_m.answer, game_mode_get(),
            g_m.saved_mode, g_m.pos, g_m.display, g_m.frames, g_resolved);
}

/* (1881) the script is about to be freed */
void interaction_mode_forget_script(const struct asb_script *s) { if (g_m.waiter == s) g_m.waiter = NULL; }

/* interaction_mode.c -- ASB API[469]..[478]. Siehe interaction_mode.h fuer
 * die ROM-Grundlage; hier steht nur, was der Port daraus macht. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "interaction_mode.h"
#include "asb_vm.h"
#include "game_mode.h"
#include "player_control.h"
#include "kamui2.h"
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
    int   answer;              /* 0x8c243e24 bzw. 0x8c243ce0            */
    char  message[128];        /* 0x8c243ddc / 0x8c243c98 / 0x8c243d18  */
    char  prompt[64];
    /* Tastenfeld */
    int   expect[IMODE_KEYPAD_DIGITS];
    int   digit[IMODE_KEYPAD_DIGITS];
    int   pos;
    char  display[16];         /* 0x8c243eb8, dort 8 Byte               */
    /* der angehaltene Aufrufer */
    asb_script_t *waiter;
    int   slot;                /* Stapelplatz des reservierten Ergebnisses */
    /* Eingabeflanken */
    int   prev_confirm, prev_cancel, prev_left, prev_right, prev_digit;
    long  frames;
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
static void modal_park(asb_script_t *s, int placeholder)
{
    g_m.waiter = s;
    g_m.slot   = -1;
    if (s) {
        asb_push_int(s, placeholder);
        g_m.slot = s->stack_top - 1;
        s->sleep_remaining = 1;
    }
}

static void modal_finish(int answer, const char *why)
{
    if (!g_m.kind) return;

    g_m.answer = answer;
    if (g_m.waiter && g_m.slot >= 0 && g_m.slot < g_m.waiter->stack_top)
        g_m.waiter->stack[g_m.slot] = (uint64_t)(uint32_t)answer;

    game_mode_set(g_m.saved_mode);
    if (g_m.kind != IMODAL_CONFIRM)   /* [470] fasst den Schalter nie an */
        player_control_set(1);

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
    g_m.kind       = kind;
    g_m.answer     = default_answer;
    g_m.saved_mode = game_mode_get();
    if (take_player) player_control_set(0);
    game_mode_set(mode);
    return 1;
}

int imode_confirm_begin(asb_script_t *s, const char *msg, const char *prompt_ref)
{
    /* FUN_8c0809ec: Vorgabeantwort 1, Modus 11, Spielerschalter unberuehrt. */
    if (!modal_begin(IMODAL_CONFIRM, 11, 1, 0)) return 0;
    snprintf(g_m.message, sizeof(g_m.message), "%s", msg ? msg : "");
    snprintf(g_m.prompt,  sizeof(g_m.prompt),  "%s", prompt_ref ? prompt_ref : "");
    modal_park(s, 1);
    fprintf(stderr, "[imode] Bestaetigung: \"%s\" (Vorgabe=1, Modus 11, "
                    "gerettet=%d)\n", g_m.message, g_m.saved_mode);
    return 1;
}

int imode_confirm2_begin(asb_script_t *s, const char *msg,
                         const char *second_ref, int p3, int default_answer)
{
    /* FUN_8c07f5bc: das 4. Argument IST die Vorgabeantwort; Modus 9;
     * Spielerschalter aus. p3 landet auf der DC bei 0x8c243d04 -- was das
     * Feld steuert, ist nicht belegt, also wird es nur mitgefuehrt. */
    if (!modal_begin(IMODAL_CONFIRM2, 9, default_answer, 1)) return 0;
    snprintf(g_m.message, sizeof(g_m.message), "%s", msg ? msg : "");
    snprintf(g_m.prompt,  sizeof(g_m.prompt),  "%s", second_ref ? second_ref : "");
    modal_park(s, default_answer);
    fprintf(stderr, "[imode] Bestaetigung2: \"%s\" (Vorgabe=%d, p3=%d, "
                    "Modus 9, gerettet=%d)\n",
            g_m.message, default_answer, p3, g_m.saved_mode);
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

int imode_special_begin(asb_script_t *s, const char *target_ref,
                        const char *resource_ref)
{
    /* FUN_8c07fe70: blockiert und gibt IMMER 1 zurueck. Beendet wird der
     * Modus von aussen -- API[478]. */
    if (!modal_begin(IMODAL_SPECIAL, 9, 1, 1)) return 0;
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
     * 0x8c243d70 zuruecksetzen und den Spieler freigeben. */
    game_mode_set(g_m.saved_mode);
    player_control_set(1);
    fprintf(stderr, "[imode] API[478] ohne offenen Sondermodus -- Modus %d, "
                    "Spieler frei\n", g_m.saved_mode);
}

void imode_exit_pin(void)
{
    if (g_m.kind == IMODAL_KEYPAD) { modal_finish(g_m.answer, "API[475]"); return; }
    game_mode_set(g_m.saved_mode);
    player_control_set(1);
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
void imode_build_confirm_widgets(void)  { build_note("Bestaetigung", "Interface_selection_*"); }
void imode_build_elevator_widgets(void) { build_note("Aufzug", "Interface_elevator_back/select/key_1..4"); }
void imode_build_keypad_widgets(void)   { build_note("Tastenfeld", "tendigit_select, tendigit_key, font_big"); }
void imode_build_punch_widgets(void)    { build_note("Schlagflaeche", "Interface_punch_back/_empty/_select/_start_hilight"); }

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
static int in_confirm(void)
{
    if (g_input.keys[SDL_SCANCODE_RETURN] || g_input.keys[SDL_SCANCODE_KP_ENTER])
        return 1;
    if (g_input.gp_buttons & (1u << 0)) return 1;   /* A */
    return 0;
}
static int in_cancel(void)
{
    if (g_input.keys[SDL_SCANCODE_ESCAPE]) return 1;
    if (g_input.gp_buttons & (1u << 1)) return 1;   /* B */
    return 0;
}
static int in_left(void)
{
    return g_input.keys[SDL_SCANCODE_LEFT] || g_input.keys[SDL_SCANCODE_A]
        || g_input.gp_left_x < -0.5f;
}
static int in_right(void)
{
    return g_input.keys[SDL_SCANCODE_RIGHT] || g_input.keys[SDL_SCANCODE_D]
        || g_input.gp_left_x > 0.5f;
}
/* 0..9 als Direkteingabe; -1 wenn keine Zifferntaste unten ist. */
static int in_digit(void)
{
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

void interaction_mode_tick(void)
{
    env_once();
    if (!g_m.kind) return;
    g_m.frames++;

    int confirm = in_confirm(), cancel = in_cancel();
    int left = in_left(), right = in_right(), digit = in_digit();
    int c_edge = confirm && !g_m.prev_confirm;
    int x_edge = cancel  && !g_m.prev_cancel;
    int l_edge = left    && !g_m.prev_left;
    int r_edge = right   && !g_m.prev_right;
    int d_edge = digit >= 0 && g_m.prev_digit < 0;
    g_m.prev_confirm = confirm; g_m.prev_cancel = cancel;
    g_m.prev_left = left; g_m.prev_right = right; g_m.prev_digit = digit;

    switch (g_m.kind) {
    case IMODAL_CONFIRM:
    case IMODAL_CONFIRM2:
        /* FUN_8c080a84: die Auswahlachse schaltet zwischen zwei Antworten,
         * die Bestaetigungstaste beendet den Modus (Rueckgabe 0). */
        if (l_edge && g_m.answer != 0) g_m.answer = 0;
        if (r_edge && g_m.answer != 1) g_m.answer = 1;
        if (c_edge) { modal_finish(g_m.answer, "bestaetigt"); return; }
        break;

    case IMODAL_KEYPAD:
        /* FUN_8c080e58: pro Stelle ein Halt, Abbruch gibt 0. */
        if (x_edge) { modal_finish(0, "abgebrochen"); return; }
        if (d_edge && g_m.pos < IMODE_KEYPAD_DIGITS) {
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

    case IMODAL_SPECIAL:
        /* Beendet wird der Sondermodus vom Skript ueber API[478]. Die
         * Abbruchtaste tut hier dasselbe, damit ein Lauf ohne das passende
         * Skript nicht feststeckt -- das ist eine Portzugabe. */
        if (x_edge) { modal_finish(1, "abgebrochen"); return; }
        break;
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
    memset(&g_m, 0, sizeof(g_m));
}

const char *imode_message(void)  { return g_m.message; }
const char *imode_display(void)  { return g_m.display; }
int  imode_answer(void)          { return g_m.answer; }
int  imode_keypad_position(void) { return g_m.pos; }
int  imode_saved_mode(void)      { return g_m.saved_mode; }
unsigned long imode_resolved_count(void) { return g_resolved; }

void interaction_mode_dump(const char *why)
{
    fprintf(stderr, "[imode] %s -- Art=%d Antwort=%d Modus=%d gerettet=%d "
                    "Stelle=%d Anzeige=\"%s\" Bilder=%ld aufgeloest=%lu\n",
            why ? why : "", g_m.kind, g_m.answer, game_mode_get(),
            g_m.saved_mode, g_m.pos, g_m.display, g_m.frames, g_resolved);
}

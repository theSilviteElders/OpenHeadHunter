/* puzzle_input.c -- siehe puzzle_input.h fuer die ROM-Grundlage und die
 * Ruecknahme zu API[459]. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "puzzle_input.h"
#include "seq_puzzle.h"
#include "inventory.h"
#include "kamui2.h"
#include "interaction_mode.h"
#include <SDL2/SDL.h>

/* Raetsel+0x35 auf der DC: die Wiederholsperre, gesetzt auf
 * `2 * DAT_8c147b38`, und dieses Globale ist hier 1.0f. */
#define PI_REPEAT_TICKS 2

static struct {
    int  cursor;
    int  ring;
    int  cooldown;
    int  prev_up, prev_down, prev_confirm;
    int  prev_ring_prev, prev_ring_next, prev_ring_swap;
    unsigned long moves, submits, ring_steps;
} g_pi;

/* NUR FUER MESSUNGEN. Ein kopfloser Lauf hat keine Tastatur, also kann ohne
 * das hier nie gezeigt werden, ob die Verdrahtung ueberhaupt traegt.
 * HH_PI_SCRIPT="ddc" spielt pro Bild ein Zeichen ein:
 *   u/d Zeiger rauf/runter, c bestaetigen, q/e Rad zurueck/vor, i Rad wechseln,
 *   .   ein Bild Pause (noetig, weil die Flankenerkennung sonst nichts sieht).
 * Ohne die Variable ist der Haken vollstaendig aus -- das ist der Kontrollarm. */
static const char *g_script = NULL;
static int         g_script_pos = -1;
static char        g_script_now = 0;

static void script_step(void)
{
    if (g_script_pos < 0) {
        const char *e = getenv("HH_PI_SCRIPT");
        g_script = (e && e[0]) ? e : "";
        g_script_pos = 0;
    }
    g_script_now = 0;
    if (!g_script[0]) return;
    if (g_script[g_script_pos]) g_script_now = g_script[g_script_pos++];
}
static int scripted(char c) { return g_script_now == c; }

static int key_up(void)
{
    if (scripted('u')) return 1;
    return g_input.keys[SDL_SCANCODE_UP] || g_input.keys[SDL_SCANCODE_W]
        || g_input.gp_left_y < -0.5f;
}
static int key_down(void)
{
    if (scripted('d')) return 1;
    return g_input.keys[SDL_SCANCODE_DOWN] || g_input.keys[SDL_SCANCODE_S]
        || g_input.gp_left_y > 0.5f;
}
static int key_confirm(void)
{
    if (scripted('c')) return 1;
    return g_input.keys[SDL_SCANCODE_RETURN] || g_input.keys[SDL_SCANCODE_KP_ENTER]
        || (g_input.gp_buttons & (1u << 0));           /* A */
}
static int key_ring_prev(void)
{
    if (scripted('q')) return 1;
    return g_input.keys[SDL_SCANCODE_Q]
        || (g_input.gp_buttons & (1u << 9));           /* LEFTSHOULDER */
}
static int key_ring_next(void)
{
    if (scripted('e')) return 1;
    return g_input.keys[SDL_SCANCODE_E]
        || (g_input.gp_buttons & (1u << 10));          /* RIGHTSHOULDER */
}
static int key_ring_swap(void)
{
    if (scripted('i')) return 1;
    return g_input.keys[SDL_SCANCODE_I]
        || (g_input.gp_buttons & (1u << 3));           /* Y */
}

/* --- das Auswahlrad ------------------------------------------------- */

static void ring_tick(void)
{
    int prev = key_ring_prev(), next = key_ring_next(), swap = key_ring_swap();
    int p_edge = prev && !g_pi.prev_ring_prev;
    int n_edge = next && !g_pi.prev_ring_next;
    int s_edge = swap && !g_pi.prev_ring_swap;
    g_pi.prev_ring_prev = prev; g_pi.prev_ring_next = next;
    g_pi.prev_ring_swap = swap;

    if (s_edge) {
        g_pi.ring = (g_pi.ring + 1) % INV_RINGS;
        fprintf(stderr, "[pi] Rad gewechselt -> %d (Eintrag id=%d)\n",
                g_pi.ring, inventory_ring_current_id(g_pi.ring));
    }
    if (!p_edge && !n_edge) return;

    /* Das Rad muss erst einmal AUF einem Eintrag stehen. `inventory_rings_
     * rebuild()` laeuft mit dem Zeiger nur nach unten und bleibt darum bei
     * -1 haengen, wenn nie jemand einen Startwert gesetzt hat -- und genau
     * das ist der Zustand, in dem dieser Port das Rad bisher liess. Auf der
     * DC oeffnet sich das Rad mit einem gesetzten Zeiger; hier uebernimmt
     * das Setzen der erste Druck. Portentscheidung, nicht ROM. */
    if (inventory_ring_cursor(g_pi.ring) < 0) {
        int seen = 0;
        for (int i = 0; i < INV_MAX_SLOTS; i++) {
            const InvSlot *d = inventory_slot(i);
            if (d) seen++;
        }
        fprintf(stderr, "[pi] Zeigersuche Rad %d: %d belegte Plaetze\n",
                g_pi.ring, seen);
        for (int i = 0; i < INV_MAX_SLOTS; i++) {
            const InvSlot *sl = inventory_slot(i);
            if (!sl || sl->id == 0 || sl->count <= 0) continue;
            if (inventory_item_category(sl->id) != g_pi.ring) continue;
            inventory_ring_set_cursor(g_pi.ring, i);
            fprintf(stderr, "[pi] Rad %d hatte keinen Zeiger -- auf Platz %d "
                            "gesetzt (id=%d)\n", g_pi.ring, i, sl->id);
            break;
        }
    }

    int before = inventory_ring_cursor(g_pi.ring);
    int after  = inventory_ring_step(g_pi.ring, n_edge ? +1 : -1);
    g_pi.ring_steps++;
    fprintf(stderr, "[pi] Rad %d: %s, Platz %d -> %d, id=%d\n",
            g_pi.ring, n_edge ? "vor" : "zurueck", before, after,
            inventory_ring_current_id(g_pi.ring));
}

/* --- das Schrittfolgen-Raetsel -------------------------------------- */

static void seq_tick(void)
{
    if (!seq_puzzle_armed()) { g_pi.cursor = 0; return; }

    int count = seq_puzzle_step_count();
    if (count <= 0) return;

    if (g_pi.cooldown > 0) { g_pi.cooldown--; }

    int up = key_up(), down = key_down(), conf = key_confirm();
    int u_edge = up   && !g_pi.prev_up;
    int d_edge = down && !g_pi.prev_down;
    int c_edge = conf && !g_pi.prev_confirm;
    g_pi.prev_up = up; g_pi.prev_down = down; g_pi.prev_confirm = conf;

    /* Die DC laesst die Richtung auch gedrueckt weiterlaufen, gebremst von
     * der Sperre bei Raetsel+0x35. Deshalb zaehlt hier nicht nur die Flanke,
     * sondern auch "gehalten und Sperre abgelaufen". */
    int step = 0;
    if (u_edge || (up && g_pi.cooldown == 0))   step = -1;
    else if (d_edge || (down && g_pi.cooldown == 0)) step = +1;

    if (step) {
        int before = g_pi.cursor;
        g_pi.cursor += step;
        if (g_pi.cursor < 0) g_pi.cursor = count - 1;
        if (g_pi.cursor >= count) g_pi.cursor = 0;
        g_pi.cooldown = PI_REPEAT_TICKS;
        g_pi.moves++;
        fprintf(stderr, "[pi] Zeiger %d -> %d (von %d Schritten, Position "
                        "%d, erwartet %d)\n",
                before, g_pi.cursor, count, seq_puzzle_position(),
                seq_puzzle_expected_value());
    }

    if (c_edge) {
        g_pi.submits++;
        fprintf(stderr, "[pi] abgegeben: Vermutung=%d gegen Position=%d\n",
                g_pi.cursor, seq_puzzle_position());
        seq_puzzle_submit_guess(g_pi.cursor);
        seq_puzzle_validate();
        fprintf(stderr, "[pi] danach: Zustand=%d scharf=%d Position=%d\n",
                seq_puzzle_state(), seq_puzzle_armed(), seq_puzzle_position());
    }
}

void puzzle_input_tick(void)
{
    /* (1329) OFF by default.  Both halves were port stand-ins, and both now
     * have the real thing:
     *   - the guess is handed in by the S52 scripts themselves (API[453] on
     *     load, API[454] on use -- S52_BOMB_SEWER_1 0x1f4/0x22d), and the
     *     two pad reads in that module are the disarm board FUN_8c03149c
     *     (seq_puzzle.c, (1325)).  Here Enter/pad-A -- Jack's action button
     *     -- submitted and validated a guess anywhere in the chapter, and on
     *     the board A (symbol 0) knocked the puzzle back to state 4.
     *   - the item rings are stepped by the pause menu's ITEM tab ((835)/
     *     (836)); here every L/R shoulder (L = crouch) turned them.
     * HH_PI=1 = the stand-in as before (also for HH_IMODE_TEST's part). */
    static int on = -1;
    if (on < 0) { const char *e = getenv("HH_PI"); on = (e && e[0] == '1') || getenv("HH_PI_SCRIPT") != NULL; }
    if (!on) return;
    script_step();
    /* Ein offener Modalzustand besitzt die Eingabe -- sonst wandert derselbe
     * Tastendruck zugleich ueber das Tastenfeld und den Raetselzeiger. Auf
     * der DC stellt sich die Frage nicht: dort laeuft waehrend
     * FUN_8c04efe0(0) ueberhaupt nur der Ruecklauf des Modus. */
    if (interaction_mode_active()) return;
    ring_tick();
    seq_tick();
}

void puzzle_input_reset(void)
{
    memset(&g_pi, 0, sizeof(g_pi));
}

int  puzzle_input_cursor(void) { return g_pi.cursor; }
int  puzzle_input_ring(void)   { return g_pi.ring; }
unsigned long puzzle_input_moves(void)      { return g_pi.moves; }
unsigned long puzzle_input_submits(void)    { return g_pi.submits; }
unsigned long puzzle_input_ring_steps(void) { return g_pi.ring_steps; }

void puzzle_input_dump(const char *why)
{
    fprintf(stderr, "[pi] %s -- Zeiger=%d Rad=%d Sperre=%d Bewegungen=%lu "
                    "Abgaben=%lu Radschritte=%lu\n",
            why ? why : "", g_pi.cursor, g_pi.ring, g_pi.cooldown,
            g_pi.moves, g_pi.submits, g_pi.ring_steps);
}

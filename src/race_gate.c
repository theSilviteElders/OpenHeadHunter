/* race_gate.c -- siehe race_gate.h fuer die Grundwahrheit. */

#include "race_track.h"
#include "race_gate.h"
#include "bike.h"
#include "asb_level.h"
#include "video_mode.h"
#include "camera.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static RaceGate g;

const RaceGate *race_gate_state(void) { return &g; }

void race_gate_reset(void)
{
    memset(&g, 0, sizeof(g));
}

int race_gate_begin(int race_index, int camera_id)
{
    /* `FUN_8c0c9f6c`. Die Stufe wird bei JEDEM Aufruf frisch gelesen, die
     * Uhr nur beim ersten. */
    g.tier = (signed char)asb_numbered_flag_query(RACE_GATE_TIER_FLAG);

    /* `FUN_8c032a72(kamera)` -- und zwar DIREKT, nicht ueber `FUN_8c037520`.
     * Das Tor mit der Modus-14-Sperre gilt hier also nicht; das Tor schaltet
     * die Kamera bedingungslos um (todo.md 541). */
    g.camera = camera_id;
    camera_slot_set_active(camera_id);

    if (!g.active) {
        g.start_ms = (int)(RACE_GATE_CLOCK_SCALE * video_clock());
        g.frame    = 0;
        fprintf(stderr, "[racegate] Tor: Rennen %d, Stufe %d -> %s "
                        "(Kamera %d, Uhr %d ms)\n",
                race_index, g.tier,
                (race_index <= g.tier) ? "FREI" : "gesperrt",
                camera_id, g.start_ms);
    }
    g.active     = 1;
    g.race_index = race_index;
    g.unlocked   = (race_index <= g.tier);
    return g.unlocked;
}

void race_gate_pass(int gate_obj, const float dest[3], int camera_id,
                    const char *next_scene)
{
    g.gate_obj = gate_obj;
    g.camera   = camera_id;
    if (dest) { g.dest[0] = dest[0]; g.dest[1] = dest[1]; g.dest[2] = dest[2]; }
    g.next_scene[0] = '\0';
    if (next_scene) {
        strncpy(g.next_scene, next_scene, sizeof(g.next_scene) - 1);
        g.next_scene[sizeof(g.next_scene) - 1] = '\0';
    }
}

void race_gate_block(float heading_deg, const float pos[3])
{
    g.heading = heading_deg * RACE_GATE_DEG2RAD_PI / RACE_GATE_DEG2RAD_DIV;
    if (pos) { g.dest[0] = pos[0]; g.dest[1] = pos[1]; g.dest[2] = pos[2]; }
}

void race_gate_launch(const float pos[3])
{
    if (pos) { g.launch[0] = pos[0]; g.launch[1] = pos[1]; g.launch[2] = pos[2]; }
    /* (917) FUN_8c0ca208: Tempo 100, Blende, FUN_8c0ca04c -- Fahrzeugziel
     * und Eingabesperre, mit dem Autopiloten FUN_8c0ca0d4 (bike.c). */
    if (pos) bike_vehicle_target(pos);
}

static int g_no_check;                   /* Selbsttest: die Ast-Grenzen ohne Pruefung messen */

int race_gate_check_ms(void)
{
    if (!g.active || g_no_check) return -1;
    int t = (int)(RACE_GATE_CLOCK_SCALE * video_clock()) - g.start_ms;   /* 0x8c0c9990 */
    return t < RACE_GATE_CHECK_MS ? (t < 0 ? 0 : t) : -1;
}

RaceGatePhase race_gate_step(void)
{
    int n;

    if (!g.active) return RACE_GATE_IDLE;
    if (race_gate_check_ms() >= 0) { g.frame = 0; return RACE_GATE_CHECK; }   /* 0x8c0c99dc */
    n = ++g.frame;

    if (g.unlocked) {
        if (n == 1)                    return RACE_GATE_OPEN;
        if (n <  RACE_GATE_FADE_FRAME) return RACE_GATE_FLY;
        if (n == RACE_GATE_FADE_FRAME) return RACE_GATE_FADE;
        if (n >  RACE_GATE_END_FRAME)  return RACE_GATE_SCENE;
        return RACE_GATE_WAIT;
    }
    if (n == 1)                    return RACE_GATE_DENY;
    if (n >  RACE_GATE_LOCK_FRAME) return RACE_GATE_RESPAWN;
    return RACE_GATE_WAIT;
}

/* ------------------------------------------------------------------ */

static int g_rg_fail;
static void chk(int ok, const char *what)
{ if (!ok) { g_rg_fail++; fprintf(stderr, "[racegate-test] ABWEICHUNG: %s\n", what); } }

static const char *phase_name(RaceGatePhase p)
{
    switch (p) {
    case RACE_GATE_IDLE:    return "idle";
    case RACE_GATE_OPEN:    return "open";
    case RACE_GATE_FLY:     return "fly";
    case RACE_GATE_FADE:    return "fade";
    case RACE_GATE_WAIT:    return "wait";
    case RACE_GATE_SCENE:   return "scene";
    case RACE_GATE_DENY:    return "deny";
    case RACE_GATE_RESPAWN: return "respawn";
    case RACE_GATE_CHECK:   return "check";
    }
    return "?";
}

/* Zaehlt die Phasen ueber `frames` Bilder und gibt das erste Bild je Phase
 * zurueck, damit der Test die GRENZEN prueft, nicht nur die Namen. */
static void run_phases(int frames, int first[9], int count[9])
{
    int i;
    for (i = 0; i < 9; i++) { first[i] = -1; count[i] = 0; }
    for (i = 1; i <= frames; i++) {
        RaceGatePhase p = race_gate_step();
        if (first[p] < 0) first[p] = i;
        count[p]++;
    }
}

void race_gate_selftest(void)
{
    int first[9], count[9], saved_tier;
    float v[3] = { 1.0f, 2.0f, 3.0f };

    if (!getenv("HH_RACEGATE_TEST")) return;
    g_rg_fail = 0;
    saved_tier = asb_numbered_flag_query(RACE_GATE_TIER_FLAG);
    g_no_check = 1;                   /* die Pruefung (918) misst dieser Test nicht */

    /* 1 -- Das Tor entscheidet an der Fortschrittsflagge 12. */
    asb_numbered_flag_write(RACE_GATE_TIER_FLAG, 2);
    race_gate_reset();
    {
        int a, b, c;
        a = race_gate_begin(0, 5);   race_gate_reset();
        b = race_gate_begin(2, 5);   race_gate_reset();
        c = race_gate_begin(3, 5);   race_gate_reset();
        fprintf(stderr, "[racegate-test] Stufe 2: Rennen 0 -> %d, 2 -> %d, 3 -> %d\n",
                a, b, c);
        chk(a == 1 && b == 1 && c == 0, "rennen_index <= stufe");
    }
    /* Kontrollfall: dasselbe Rennen 3, aber Stufe 3. */
    asb_numbered_flag_write(RACE_GATE_TIER_FLAG, 3);
    {
        int c = race_gate_begin(3, 5);
        fprintf(stderr, "[racegate-test] Kontrolle -- Stufe 3: Rennen 3 -> %d\n", c);
        chk(c == 1, "Kontrollfall zur Stufe");
    }
    race_gate_reset();

    /* 2 -- Grad nach Bogenmass (FUN_8c0ca008). */
    race_gate_block(180.0f, v);
    fprintf(stderr, "[racegate-test] 180 Grad -> %.7f (pi = %.7f)\n",
            race_gate_state()->heading, (double)RACE_GATE_DEG2RAD_PI);
    chk(fabsf(race_gate_state()->heading - RACE_GATE_DEG2RAD_PI) < 1e-5f,
        "180 Grad = pi");
    race_gate_block(90.0f, v);
    fprintf(stderr, "[racegate-test] 90 Grad -> %.7f, Ort (%.0f, %.0f, %.0f)\n",
            race_gate_state()->heading, race_gate_state()->dest[0],
            race_gate_state()->dest[1], race_gate_state()->dest[2]);
    chk(fabsf(race_gate_state()->heading - RACE_GATE_DEG2RAD_PI / 2.0f) < 1e-5f
        && race_gate_state()->dest[2] == 3.0f, "90 Grad + Ort");

    /* 3 -- Der freie Ast: Grenzen bei 1, 50 und 60. */
    asb_numbered_flag_write(RACE_GATE_TIER_FLAG, 9);
    race_gate_reset();
    race_gate_begin(1, 7);
    race_gate_pass(42, v, 7, "Factoryarea_Online_Race");
    run_phases(70, first, count);
    fprintf(stderr, "[racegate-test] frei: open@%d fly@%d(%d) fade@%d wait@%d(%d) scene@%d\n",
            first[RACE_GATE_OPEN], first[RACE_GATE_FLY], count[RACE_GATE_FLY],
            first[RACE_GATE_FADE], first[RACE_GATE_WAIT], count[RACE_GATE_WAIT],
            first[RACE_GATE_SCENE]);
    chk(first[RACE_GATE_OPEN] == 1 && first[RACE_GATE_FLY] == 2
        && count[RACE_GATE_FLY] == 48 && first[RACE_GATE_FADE] == 50
        && first[RACE_GATE_WAIT] == 51 && count[RACE_GATE_WAIT] == 10
        && first[RACE_GATE_SCENE] == 61, "freier Ast: 1 / 2..49 / 50 / 51..60 / 61+");
    chk(first[RACE_GATE_DENY] < 0 && first[RACE_GATE_RESPAWN] < 0,
        "freier Ast betritt den gesperrten nicht");
    fprintf(stderr, "[racegate-test] Szenenname: '%s', Tor-Objekt %d, Kamera %d\n",
            race_gate_state()->next_scene, race_gate_state()->gate_obj,
            race_gate_state()->camera);
    chk(!strcmp(race_gate_state()->next_scene, "Factoryarea_Online_Race")
        && race_gate_state()->gate_obj == 42 && race_gate_state()->camera == 7,
        "API[516] legt Objekt, Kamera und Szenenname ab");

    /* 4 -- Der gesperrte Ast: Grenzen bei 1 und 10. */
    asb_numbered_flag_write(RACE_GATE_TIER_FLAG, 0);
    race_gate_reset();
    race_gate_begin(5, 3);
    run_phases(20, first, count);
    fprintf(stderr, "[racegate-test] gesperrt: deny@%d wait@%d(%d) respawn@%d(%d)\n",
            first[RACE_GATE_DENY], first[RACE_GATE_WAIT], count[RACE_GATE_WAIT],
            first[RACE_GATE_RESPAWN], count[RACE_GATE_RESPAWN]);
    chk(first[RACE_GATE_DENY] == 1 && first[RACE_GATE_WAIT] == 2
        && count[RACE_GATE_WAIT] == 9 && first[RACE_GATE_RESPAWN] == 11,
        "gesperrter Ast: 1 / 2..10 / 11+");
    chk(first[RACE_GATE_OPEN] < 0 && first[RACE_GATE_SCENE] < 0,
        "gesperrter Ast betritt den freien nicht");

    /* 5 -- Ohne begin() taktet nichts. */
    race_gate_reset();
    fprintf(stderr, "[racegate-test] ohne begin(): %s\n", phase_name(race_gate_step()));
    chk(race_gate_step() == RACE_GATE_IDLE, "kein Tor ohne API[518]");

    /* 6 -- Die Uhr steht in MILLISEKUNDEN und laeuft nur einmal an.
     *      Der Selbsttest laeuft vor dem ersten Bild, also stuende die Uhr
     *      sonst auf 0 -- und 0 == 0 waere kein Test. Erst vorstellen. */
    race_gate_reset();
    { int k; for (k = 0; k < 37; k++) video_clock_advance(); }
    chk(video_clock() > 0.0f, "Uhr laeuft ueberhaupt");
    race_gate_begin(0, 0);
    {
        int t1 = race_gate_state()->start_ms;
        int f1;
        race_gate_step(); race_gate_step();
        f1 = race_gate_state()->frame;
        race_gate_begin(0, 0);            /* zweiter Aufruf */
        fprintf(stderr, "[racegate-test] Uhr: start_ms=%d (Sekunden %.3f), "
                        "Bild vor 2. begin=%d, danach=%d\n",
                t1, (double)video_clock(), f1, race_gate_state()->frame);
        chk(t1 == (int)(RACE_GATE_CLOCK_SCALE * video_clock())
            && race_gate_state()->start_ms == t1
            && race_gate_state()->frame == f1,
            "start_ms nur beim ersten begin(), Bildzaehler laeuft weiter");
    }

    /* 7 -- Die Assets, so wie FUN_8c0c96e4 sie laedt. */
    fprintf(stderr, "[racegate-test] Assets: %s%s / %s%s / %d x %s%s, "
                    "Klaenge %s %s %s %s\n",
            RACE_GATE_DIR, RACE_GATE_SPRITE_BACK,
            RACE_GATE_DIR, RACE_GATE_SPRITE_LOGO,
            RACE_GATE_INDICATORS, RACE_GATE_DIR, RACE_GATE_SPRITE_IND,
            RACE_GATE_SND_LOOP, RACE_GATE_SND_P, RACE_GATE_SND_F, RACE_GATE_SND_B);
    chk(RACE_GATE_INDICATORS == 24, "24 Anzeigen");

    /* 8 -- API[519] legt den Startort ab, getrennt vom Ziel aus API[516]. */
    race_gate_reset();
    {
        float a[3] = { 18142.0f, 173.0f, -51673.0f };   /* Korpuswert */
        float b[3] = { 7.0f, 8.0f, 9.0f };
        race_gate_launch(a);
        race_gate_pass(1, b, 0, "X");
        fprintf(stderr, "[racegate-test] launch=(%.0f, %.0f, %.0f) dest=(%.0f, %.0f, %.0f) "
                        "Tempo %.0f\n",
                race_gate_state()->launch[0], race_gate_state()->launch[1],
                race_gate_state()->launch[2], race_gate_state()->dest[0],
                race_gate_state()->dest[1], race_gate_state()->dest[2],
                (double)RACE_GATE_LAUNCH_SPEED);
        chk(race_gate_state()->launch[0] == 18142.0f
            && race_gate_state()->dest[0] == 7.0f,
            "zwei getrennte Orte");
    }

    race_gate_reset();
    asb_numbered_flag_write(RACE_GATE_TIER_FLAG, saved_tier);
    g_no_check = 0;
    bike_input_unlock();              /* Teil 8 hat ueber race_gate_launch die Sperre gesetzt */
    fprintf(stderr, "[racegate-test] %s (%d Abweichungen)\n",
            g_rg_fail ? "FEHLER" : "in Ordnung", g_rg_fail);
}


/* ---- (691) the race clock ------------------------------------------- */

static int g_rc_frames;             /* _DAT_8c25b338 */
static int g_rc_start_ms = -1;      /* rec+0xc: -1 = no start pending */
static int g_rc_last = -2;          /* DAT_8c151b68, ROM initial value */
static int g_rc_running;            /* rec+0x28 == 3 */
static int g_rc_place;              /* (1363) rec+0x14 pending: the grid placement */

static int race_clock_ms(void)      /* FUN_8c0b1014 */
{
    int rate = video_60hz() ? 30 : 25;
    return g_rc_frames * 1000 / rate;
}

int race_clock_running(void) { return g_rc_running; }   /* (1318) tracker state 3 */
/* (2039) the grid hold 0x8c2e1724 (vehicle record +0x1b8): 1 from the placing
 * (0x8c0b0f10) to the start (0x8c0afb5e).  HH_RACE_START_OLD=1 = alt. */
int race_start_old(void)
{
    static int v = -1;
    if (v < 0) { const char *e = getenv("HH_RACE_START_OLD"); v = (e && e[0] == '1'); }
    return v;
}
int race_clock_held(void) { return !race_start_old() && g_rc_start_ms >= 0 && !g_rc_running; }

void race_clock_reset(void)
{
    g_rc_frames = 0; g_rc_start_ms = -1; g_rc_last = -2; g_rc_running = 0; g_rc_place = 0;
}

void race_clock_arm(void)           /* FUN_8c0b06e0 */
{
    g_rc_frames = 0;
    g_rc_start_ms = race_clock_ms() + 5000;
    g_rc_running = 0;
    g_rc_place = 1;                 /* (1363) rec+0x14 = now */
    fprintf(stderr, "[race] clock armed: start in 5 s, countdown to the level script (event 6)\n");
}

void race_clock_tick(int steps)     /* FUN_8c0afa84's head */
{
    if (g_rc_start_ms < 0 && !g_rc_running) return;
    for (int i = 0; i < steps; i++) {
        g_rc_frames++;
        int now = race_clock_ms();
        if (g_rc_place) { g_rc_place = 0; race_track_place_racer(0); }   /* (1363) FUN_8c0afa84 -> FUN_8c0b0d28 */
        int start = g_rc_start_ms >= 0 ? g_rc_start_ms : 0;
        if (g_rc_running) race_track_tick(now);                 /* (694) FUN_8c0af6dc */
        if (g_rc_start_ms < 0) continue;
        int d = start - now;
        int n = d / 1000; if (d < 0 && d % 1000 != 0) n--;      /* floor */
        if (n <= 3 && n >= -2 && n != g_rc_last) {
            fprintf(stderr, "[race] countdown: %d s to go -> event 6 (%d)\n", n, g_rc_last);
            asb_event_to_level_script(6, (uint32_t)g_rc_last, 0);
            g_rc_last = n;
        }
        if (now >= start && !g_rc_running) { g_rc_running = 1; fprintf(stderr, "[race] the race is on\n"); }
        if (n < -2) g_rc_start_ms = -1;                         /* nothing more to send */
    }
}

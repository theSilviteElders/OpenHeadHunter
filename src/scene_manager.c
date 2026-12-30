#include "idle_dimmer.h"
#include <SDL.h>
#include <stdlib.h>
#include <stdio.h>
#include "acm_play.h"
#include "redfight.h"
#include "ship_puzzle.h"
#include "safe_puzzle.h"
#include "end_credits.h"
#include "game_stats.h"
#include "bike.h"
#include "follow_job.h"
#include "pause_menu.h"
#include "scene_manager.h"
#include "lighting.h"
#include <stdio.h>
#include <string.h>

static SceneDescriptor g_scenes[MAX_SCENES];
static int g_current = -1;
static int g_next = -1;
static int g_inited = 0;
static int g_transitioning = 0;

void scene_manager_init(void)
{
    memset(g_scenes, 0, sizeof(g_scenes));
    g_current = -1;
    g_next = -1;
    g_inited = 1;
    fprintf(stderr, "[scene_mgr] Scene manager initialized (%d slots)\n", MAX_SCENES);
}

int scene_register(int id, const SceneDescriptor *desc)
{
    if (!g_inited) return -1;
    if (id < 0 || id >= MAX_SCENES) return -1;
    if (!desc) return -1;
    g_scenes[id] = *desc;
    if (desc->name)
        fprintf(stderr, "[scene_mgr] Registered scene %2d: %s\n", id, desc->name);
    return 0;
}

void scene_set(int id)
{
    if (id < 0 || id >= MAX_SCENES) return;
    if (!g_scenes[id].init && !g_scenes[id].update && !g_scenes[id].render) {
        fprintf(stderr, "[scene_mgr] Cannot switch to empty scene slot %d\n", id);
        return;
    }
    g_next = id;
    g_transitioning = 1;
    const char *name = g_scenes[id].name ? g_scenes[id].name : "?";
    fprintf(stderr, "[scene_mgr] Queued transition to scene %d: %s\n", id, name);
}

int scene_get_current(void)
{
    return g_current;
}

const char *scene_get_name(int id)
{
    if (id < 0 || id >= MAX_SCENES) return NULL;
    return g_scenes[id].name;
}


static void scene_update_inner(float dt);

/* `HH_PHASE=<sekunden>` -- Aktualisieren und Zeichnen getrennt messen.
 * Ohne die Variable kostet es einen Vergleich. Zusammen mit `HH_FPS`
 * (sdk/impl/kamui2.c) beantwortet es die Frage, die "es ruckelt" offen
 * laesst: welche der beiden Phasen die Zeit frisst. */
static double phase_win(void)
{
    static double w = -1.0;
    if (w < 0.0) { const char *e = getenv("HH_PHASE"); w = e ? atof(e) : 0.0; }
    return w;
}

static double phase_now_ms(void)
{
    return (double)SDL_GetPerformanceCounter() * 1000.0
         / (double)SDL_GetPerformanceFrequency();
}

static double g_ph_update, g_ph_render, g_ph_t0;
static int    g_ph_frames;

static void phase_report(void)
{
    double w = phase_win();
    double now;
    if (w <= 0.0) return;
    now = phase_now_ms();
    if (g_ph_t0 == 0.0) { g_ph_t0 = now; return; }
    if (now - g_ph_t0 < w * 1000.0) return;
    long lo = 0, lin = 0, lall = 0;
    hh_light_candidate_stats(&lo, &lin, &lall);
    fprintf(stderr, "[phase] %d Bilder: Aktualisieren %.1f ms, Zeichnen %.1f ms "
            "(je Bild, Rest %.1f ms; Lichter je Objekt %.1f von %.1f)\n",
            g_ph_frames,
            g_ph_frames ? g_ph_update / g_ph_frames : 0.0,
            g_ph_frames ? g_ph_render / g_ph_frames : 0.0,
            g_ph_frames ? ((now - g_ph_t0) - g_ph_update - g_ph_render) / g_ph_frames : 0.0,
            lo ? (double)lin / lo : 0.0, lo ? (double)lall / lo : 0.0);
    g_ph_t0 = now; g_ph_frames = 0; g_ph_update = g_ph_render = 0.0;
}

void scene_update(float dt)
{
    double t0 = phase_win() > 0.0 ? phase_now_ms() : 0.0;
    scene_update_inner(dt);
    if (phase_win() > 0.0) { g_ph_update += phase_now_ms() - t0; g_ph_frames++; }
}

static void scene_update_inner(float dt)
{
    if (!g_inited) return;

    // Handle pending scene transition
    if (g_transitioning && g_next >= 0) {
        // Shutdown current
        if (g_current >= 0 && g_scenes[g_current].shutdown)
            g_scenes[g_current].shutdown();

        // Init next
        int prev = g_current;
        g_current = g_next;
        g_next = -1;
        g_transitioning = 0;

        if (g_scenes[g_current].init) {
            int ok = g_scenes[g_current].init();
            if (!ok) {
                fprintf(stderr, "[scene_mgr] Scene %d init failed\n", g_current);
                g_current = prev;
                return;
            }
        }
        fprintf(stderr, "[scene_mgr] Transition complete: now in scene %d (%s)\n",
                g_current, g_scenes[g_current].name ? g_scenes[g_current].name : "?");
    }

    // Update current
    if (g_current >= 0 && g_scenes[g_current].update)
        g_scenes[g_current].update(dt);

    /* (445) Der `.ACM`-Cutscene-Abspieler haengt hier, weil `scene_update()`
     * der einzige unbedingt je Bild gerufene Punkt ausserhalb von
     * `game_main.c` ist. Auf der Konsole steht der Schritt an derselben
     * Stelle relativ zum Spiel: `FUN_8c04bb68` ist der Bildhaken des
     * Spielmodus 0x17 und laeuft in derselben Hauptschleife wie alles
     * andere. Tut nichts, solange keine Szene laeuft. */
    acm_play_tick(dt);
    redfight_tick();                            /* (1740) */
    ship_puzzle_tick(dt);                       /* (1745) */
    safe_puzzle_tick(dt);                       /* (1746) */
    end_credits_tick(dt);                       /* (1763) */
    game_stats_tick(dt);
    if (bike_active()) game_stats_bike(dt, (float)bike_kmh());
    /* Positions-Folgeauftraege (API[40]/[41], todo.md 553) -- der DC
     * arbeitet sie in FUN_8c0a1340 je Bild ab. */
    if (follow_job_early()) follow_job_tick();
    /* Das Pausenmenue oeffnet und schliesst sich am Spielmodus (565). */
    pause_menu_tick(dt);
    idle_dimmer_tick();                         /* (1351) FUN_8c0ce2f8 */
}

void scene_render(void)
{
    double t0 = phase_win() > 0.0 ? phase_now_ms() : 0.0;
    if (g_current >= 0 && g_scenes[g_current].render)
        g_scenes[g_current].render();
    if (phase_win() > 0.0) { g_ph_render += phase_now_ms() - t0; phase_report(); }
}

int scene_is_transitioning(void)
{
    return g_transitioning;
}

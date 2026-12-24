/* (997) Die AMCO-Kartenleser-Vignette, API[261].  See keycard_vignette.h. */
#include "keycard_vignette.h"

#include <stdio.h>
#include <stdlib.h>

#include "asb_vm.h"
#include "asb_level.h"
#include "game_mode.h"
#include "object.h"
#include "player_control.h"
#include "positional_audio.h"
#include "use_prompt.h"
#include "kamui2.h"

static struct {
    int    active;
    struct asb_script *waiter;
    int    slot;
    int    icon, a, b;        /* objman-Plaetze, -1 = keins */
    float  t;                 /* Sekunden seit dem Start */
    int    step;              /* naechstes Ereignis der Folge */
    int    mode_handle;
} g_kv;

int asb_script_is_blocked_chain(struct asb_script *s) __attribute__((weak));

int keycard_vignette_blocks(struct asb_script *s)
{
    return g_kv.active && s && s == g_kv.waiter;
}

static int kv_block_fn(asb_script_t *s)
{
    if (keycard_vignette_blocks(s)) return 1;
    return asb_script_is_blocked_chain ? asb_script_is_blocked_chain(s) : 0;
}

static GameObject *kv_obj(int i)
{
    ObjectManager *m = objman_get_global();
    return (m && i >= 0) ? objman_get(m, i) : NULL;
}

/* Klang 0x2b/n an A: FUN_8c0d6462(G_8c240130, n, 1.0, 0, 1000) */
static void kv_sound(int n)
{
    static const char *k[4] = { "HQ\\AmcoCardInsert", "HQ\\AmcoCardScan",
                                "HQ\\AmcoAccessLight", "HQ\\AmcoElecBolt2" };
    GameObject *a = kv_obj(g_kv.a);
    if (!a || n < 0 || n > 3) return;
    int h = pos_audio_emitter_start(k[n], a->pos[0], a->pos[1], a->pos[2], 0.0f, 1000.0f, 1.0f, 0, 1);
    fprintf(stderr, "[keycard] Klang '%s' -> Quelle %d\n", k[n], h);
}

/* Zeitplan in Takten zu 1/30 s: Bild 21, dann die drei eingebetteten
 * Wartezeiten 60/15/30 (der Bildzaehler steht waehrenddessen), dann die
 * restlichen 50 Bilder bis 71. */
#define KV_T(f) ((float)(f) / 30.0f)

static void kv_tick(void)
{
    if (!g_kv.active) return;
    g_kv.t += kmyGetDeltaTime();
    if (g_kv.step == 0 && g_kv.t >= KV_T(21 + 60)) {
        if (g_kv.a < 0) { g_kv.step = 3; }                 /* A == 0: Folge entfaellt */
        else {
            kv_sound(0);
            use_prompt_show_icon(g_kv.icon);
            fprintf(stderr, "[keycard] Karte eingesteckt (Symbol %d)\n", g_kv.icon);
            g_kv.step = 1;
        }
    }
    if (g_kv.step == 1 && g_kv.t >= KV_T(21 + 60 + 15)) { kv_sound(1); g_kv.step = 2; }
    if (g_kv.step == 2 && g_kv.t >= KV_T(21 + 60 + 15 + 30)) {
        kv_sound(2); kv_sound(3);
        GameObject *a = kv_obj(g_kv.a), *b = kv_obj(g_kv.b);
        if (b) b->flags &= ~OBJ_FLAG_VISIBLE;
        if (a) a->flags |= OBJ_FLAG_VISIBLE;
        fprintf(stderr, "[keycard] Freigabe: Objekt %d versteckt, Objekt %d gezeigt\n", g_kv.b, g_kv.a);
        g_kv.step = 3;
    }
    float end = (g_kv.a < 0) ? KV_T(71) : KV_T(71 + 60 + 15 + 30);
    if (g_kv.t >= end) {
        if (g_kv.waiter && g_kv.slot >= 0 && g_kv.slot < g_kv.waiter->stack_top)
            g_kv.waiter->stack[g_kv.slot] = 0;             /* G_8c247504 bleibt 0 */
        game_mode_pop(g_kv.mode_handle);
        g_kv.mode_handle = 0;
        player_control_set(1);
        g_kv.active = 0;
        g_kv.waiter = NULL;
        fprintf(stderr, "[keycard] Ende nach %.2f s\n", g_kv.t);
    }
}

int keycard_vignette_start(struct asb_script *s, int icon, int obj_a, int obj_b)
{
    if (g_kv.active) return 0;
    static int hooked = 0;
    if (!hooked) { hooked = 1; kmyAddOverlayHook(kv_tick); }
    g_kv.active = 1;
    g_kv.icon = icon; g_kv.a = obj_a; g_kv.b = obj_b;
    g_kv.t = 0.0f; g_kv.step = 0;
    g_kv.mode_handle = game_mode_push(0x10);
    player_control_set(0);
    g_kv.waiter = s;
    g_kv.slot = -1;
    if (s) {
        asb_push_int(s, 0);
        g_kv.slot = s->stack_top - 1;
        s->sleep_remaining = 1;
        asb_set_script_block_fn(kv_block_fn);
    }
    GameObject *oa = kv_obj(obj_a), *ob = kv_obj(obj_b);
    fprintf(stderr, "[keycard] Vignette: Symbol %d, A = Objekt %d '%s' (sichtbar %d), B = Objekt %d '%s' (sichtbar %d)\n",
            icon, obj_a, oa ? oa->name : "-", oa ? !!(oa->flags & OBJ_FLAG_VISIBLE) : -1,
            obj_b, ob ? ob->name : "-", ob ? !!(ob->flags & OBJ_FLAG_VISIBLE) : -1);
    return 1;
}

/* (1881) the script is about to be freed */
void keycard_vignette_forget_script(const struct asb_script *s) { if (g_kv.waiter == s) g_kv.waiter = NULL; }

/* (1897) the level goes away during the vignette */
void keycard_vignette_level_reset(void)
{
    if (!g_kv.active) return;
    if (g_kv.mode_handle) game_mode_pop(g_kv.mode_handle);
    g_kv.mode_handle = 0; g_kv.active = 0; g_kv.waiter = NULL;
    player_control_set(1);
}

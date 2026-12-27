/* (987) Das BANKHACK-Raetsel, Logik.  See bankhack.h. */
#include "bankhack.h"
#include "dc_rng.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* 0x8c1518dc: vier Vorlagen zu 16 Byte; ein 3x3-Brett liest ueber seine
 * Vorlage hinaus in die naechste -- im ROM so, hier ebenso. */
static const int k_presets[24] = {
    0, 1, 1, 0,  3, 2, 0, 2,  0, 2, 1, 3,  3, 2, 2, 3,  0, 3, 3, 3,  0, 1, 0, 1
};
/* 0x8c13cc3c: Limit je Stufe in Sekunden. */
static const float k_limit[9] = { 0, 0, 15, 0, 15, 0, 20, 0, 0 };

static struct {
    int   active;
    float t;                  /* G_8c147b28 */
    int   stage, target;      /* G_8c25aeac, G_8c25aeb0 */
    float stamp;              /* G_8c25aeb8 */
    int   tries;              /* G_8c25aecc */
    int   w, h;               /* G_8c25acf0, G_8c25acec */
    int   code[9];            /* 0x8c25ad84 */
    float pos[9][3];          /* 0x8c25acf4, Schritt 12 */
    int   entry[9];           /* 0x8c25adb4 */
    int   queue[40];          /* 0x8c25ade4 */
    int   cx, cy;             /* G_8c25aebc, G_8c25aec0 */
    int   timed_out;          /* Port: Meldung "Error" nur einmal je Runde */
    const char *msg;          /* vorbereitete Ansage (FUN_8c02e41c(3, name)) */
    const char *cue;          /* gestartete Ansage (FUN_8c02e43c(3, 0)), einmal abholen */
    int   result;             /* G_8c25aed0 */
} g;

/* (992) FUN_8c0d6a64(gruppe, nr, 4, 0, lautst.) -- Gruppe 0x34 = Puzzles\Bank\
 * (0 denied, 1 granted, 2 drone_loop, 3 swoosh, 4 zoom, 5 bankatmos, 6 Tick),
 * 0x26 = Menu\Input* (0 Horizontal, 1 Vertical, 2 OK, 3 Cancel). */
static void (*g_snd)(int group, int idx, float vol, int cents);
void bankhack_set_sound_fn(void (*fn)(int group, int idx, float vol, int cents)) { g_snd = fn; }
static void snd(int group, int idx, float vol) { if (g_snd) g_snd(group, idx, vol, 0); }
static int g_tick_step = -1;   /* G_8c151a58 / G_8c151a60 als Zwanzigstel */
/* (996) G_8c151a5c (Eingabe) / G_8c151a64 (Zeigen): Fuenferzaehler, nie
 * zurueckgesetzt (BSS).  Steht er vor dem Erhoehen auf 0, bekommt der Tick
 * FUN_8c0d6e94(klang, 300) -- 300 Cent hoeher (0x8c0ab2a2..0x8c0ab2c6). */
static int g_tick5[2];
static void tick(int which)
{
    if (g_snd) g_snd(0x34, 6, 0.1f, g_tick5[which] == 0 ? 300 : 0);
    g_tick5[which] = (g_tick5[which] + 1) % 5;
}

/* (1941) FUN_8c0b6cc4 includes BOTH ends: 0..3.  The port left out 3, so the
 * fourth layout (3 2 2 3) never came up.  HH_BANKHACK_RAND_OLD=1 = alt. */
static int dc_rand(int lo, int hi)
{
    static int old = -1;
    if (old < 0) { const char *e = getenv("HH_BANKHACK_RAND_OLD"); old = e && e[0] == '1'; }
    return old ? (hi <= lo ? lo : lo + rand() % (hi - lo)) : dc_rand_range(lo, hi);
}

int bankhack_active(void)            { return g.active; }
int bankhack_stage(void)             { return g.stage; }
int bankhack_target_stage(void)      { return g.target; }
float bankhack_stage_time(void)      { return g.t - g.stamp; }
float bankhack_limit(void)           { return (g.stage >= 0 && g.stage < 9) ? k_limit[g.stage] : 0.0f; }
int bankhack_tries(void)             { return g.tries; }
void bankhack_board(int *w, int *h)  { if (w) *w = g.w; if (h) *h = g.h; }
int bankhack_code(int c)             { return (c >= 0 && c < 9) ? g.code[c] : 4; }
int bankhack_entry(int c)            { return (c >= 0 && c < 9) ? g.entry[c] : 4; }
void bankhack_cursor(int *x, int *y) { if (x) *x = g.cx; if (y) *y = g.cy; }
void bankhack_cell_pos(int c, float out[3])
{
    if (c < 0 || c >= 9) { out[0] = out[1] = out[2] = 0.0f; return; }
    out[0] = g.pos[c][0]; out[1] = g.pos[c][1]; out[2] = g.pos[c][2];
}
const char *bankhack_message(void)   { return g.msg; }
const char *bankhack_take_cue(void)  { const char *c = g.cue; g.cue = NULL; return c; }

/* FUN_8c0a9b68 */
static void setup_board(int k)
{
    static const int dims[3][2] = { { 2, 2 }, { 2, 3 }, { 3, 3 } };   /* (acf0, acec) */
    if (k < 0) k = 0;
    if (k > 2) k = 2;
    g.w = dims[k][0];
    g.h = dims[k][1];
    const int *base = &k_presets[dc_rand(0, 3) * 4];
    for (int y = 0; y < g.h; y++)
        for (int x = 0; x < g.w; x++) {
            int c = y * g.w + x;
            float *p = g.pos[c];
            if (k == 0) {          /* 0x8c0a9c22 */
                p[0] = (float)(150 * x - 150); p[1] = (float)(200 * y - 100); p[2] = 0.0f;
            } else if (k == 1) {   /* 0x8c0a9cac */
                p[0] = (float)(150 * x) - 300.0f; p[1] = (float)(150 * y) - 300.0f;
                p[2] = (float)(50 * x + 50 * y) - 200.0f;
            } else {               /* 0x8c0a9d54 */
                p[0] = -500.0f; p[1] = (float)(200 * y - 300); p[2] = (float)(150 * x - 150);
            }
            g.code[c]  = base[c];
            g.entry[c] = 4;
        }
}

/* FUN_8c0a9b24 */
static void roll_queue(void)
{
    for (int i = 0; i < 40; i++) g.queue[i] = dc_rand(0, 3);
}

/* FUN_8c0aa2aa */
static int solved(void)
{
    for (int c = 0; c < g.w * g.h; c++)
        if (g.entry[c] != g.code[c]) return 0;
    return 1;
}

/* FUN_8c0aa034, mit dem Wert, den die Taste in G_8c25ade4 gelegt hat */
static void place(int value)
{
    g.entry[g.cy * g.w + g.cx] = value;
    for (int i = 0; i < 30; i++) g.queue[i] = g.queue[i + 1];
    g.queue[20] = dc_rand(0, 3);
}

void bankhack_start(void)
{
    memset(&g, 0, sizeof g);
    g.active = 1;
    g.stage  = 0;
    g.target = 1;
    g.tries  = 3;
    g.result = -1;
    g.w = g.h = 2;
    for (int c = 0; c < 9; c++) g.code[c] = g.entry[c] = 4;
}

static void enter_stage(void)
{
    snd(0x34, 3, 1.0f);                                /* 0x8c0aa7fa swoosh */
    g_tick_step = -1;
    g.stamp = g.t;
    g.msg = NULL;
    if (g.stage == 1 || g.stage == 3 || g.stage == 5) {
        setup_board((g.stage - 1) >> 1);
        g.queue[0] = 5;
    } else if (g.stage == 2 || g.stage == 4 || g.stage == 6) {
        g.cx = g.cy = 1;
        g.timed_out = 0;
        roll_queue();
    }
}

int bankhack_tick(float dt, const BankhackInput *in)
{
    if (!g.active) return g.result;
    static const BankhackInput none = { 0, 0, -1, 0 };
    if (!in) in = &none;
    g.t += dt;
    float el = g.t - g.stamp;

    if (g.stage != g.target) {                         /* Uebergang */
        if (el > 1.5f || in->press) {
            g.stage = g.target;
            enter_stage();
        }
        return -1;
    }
    switch (g.stage) {
    case 1: case 3: case 5:                            /* Code zeigen */
        if (el > 15.0f || in->press) { g.target++; g.stamp = g.t; snd(0x34, 3, 1.0f); return -1; }
        {   int step = (int)(el / 15.0f * 20.0f);       /* 0x8c0ab4da: Tick je Zwanzigstel */
            if (step != g_tick_step) { g_tick_step = step; tick(1); } }
        return -1;
    case 2: case 4: case 6: {                          /* eingeben */
        float L = k_limit[g.stage];
        if (el > L + 8.0f) {                           /* 0x8c0aa9a6 */
            g.result = 1; g.active = 0;
            return g.result;
        }
        if (el > L + 3.0f) {                           /* 0x8c0aaa00 */
            if (g.tries == 0) return -1;
            g.cue = g.msg;                             /* 0x8c0aaa5e / 0x8c0aaa88 */
            snd(0x34, 4, 1.0f);                        /* zoom, beide Zweige */
            if (solved()) {
                g.target++;
            } else {
                if (--g.tries == 0) return -1;
                g.target = (g.stage == 2) ? 1 : g.stage - 3;
            }
            g.stamp = g.t;
            return -1;
        }
        if (el < L) {
            {   int step = (int)(el / L * 20.0f);       /* 0x8c0ab284 */
                if (step != g_tick_step) { g_tick_step = step; tick(0); } }
            /* 0x8c0aab74..0x8c0aac72: am Rand geklemmt und still, sonst Klang */
            g.cx += in->dx; g.cy += in->dy;
            if (g.cx < 0) g.cx = 0;
            else if (g.cx >= g.w) g.cx = g.w - 1;
            else if (in->dx) snd(0x26, 0, 1.0f);
            if (g.cy < 0) g.cy = 0;
            else if (g.cy >= g.h) g.cy = g.h - 1;
            else if (in->dy) snd(0x26, 1, 1.0f);
            if (in->button >= 0 && in->button <= 3) {
                snd(0x26, 2, 1.0f);                    /* 0x8c0aac8c InputOK */
                place(in->button);
                if (solved()) {                        /* 0x8c0aad6a */
                    g.stamp = g.t - L;
                    snd(0x34, 1, 0.25f);                /* 0x8c0aada2 granted */
                    g.msg = (g.stage == 6) ? "EncriptionCodeVerified_2" : "EncriptionCodeVerified_1";
                }
            }
        } else if (!g.timed_out && !solved()) {        /* 0x8c0aacb8 */
            g.timed_out = 1;
            snd(0x34, 0, 0.5f);                        /* 0x8c0aacf0 denied */
            g.msg = (g.tries - 1 == 0) ? "EncriptionCodeError_2" : "EncriptionCodeError_1";
        }
        return -1;
    }
    case 7:
        if (el > 4.5f) { g.result = 2; g.active = 0; return g.result; }
        return -1;
    default:
        return -1;
    }
}

/* ------------------------------------------------------------------ */

/* Ein Spieler, der den Code kennt: faehrt mit dem Cursor jedes Feld an und
 * setzt den Wert, ein Schritt je Bild. */
void bankhack_perfect_input(BankhackInput *in)
{
    memset(in, 0, sizeof *in);
    in->button = -1;
    if (g.stage != g.target) return;
    if (g.stage != 2 && g.stage != 4 && g.stage != 6) return;
    if (bankhack_stage_time() >= k_limit[g.stage]) return;
    for (int c = 0; c < g.w * g.h; c++) {
        if (g.entry[c] == g.code[c]) continue;
        int x = c % g.w, y = c / g.w;
        if (x != g.cx) { in->dx = x > g.cx ? 1 : -1; return; }
        if (y != g.cy) { in->dy = y > g.cy ? 1 : -1; return; }
        in->button = g.code[c];
        return;
    }
}

static int run(const char *name, int perfect, float *secs)
{
    bankhack_start();
    int last = -1, r = -1;
    float t = 0.0f;
    while (r < 0 && t < 600.0f) {
        BankhackInput in;
        if (perfect) bankhack_perfect_input(&in);
        else { memset(&in, 0, sizeof in); in.button = -1; }
        r = bankhack_tick(1.0f / 30.0f, &in);
        t += 1.0f / 30.0f;
        if (g.stage != last) {
            last = g.stage;
            fprintf(stderr, "[bankhack] %s: t=%6.2f Stufe %d Brett %dx%d Versuche %d Code",
                    name, t, g.stage, g.w, g.h, g.tries);
            for (int c = 0; c < g.w * g.h; c++) fprintf(stderr, " %d", g.code[c]);
            fprintf(stderr, "\n");
        }
    }
    *secs = t;
    return r;
}

void bankhack_selftest(void)
{
    const char *e = getenv("HH_BANKHACK_SELFTEST");
    if (!e || e[0] == '0') return;
    float a, b;
    int ra = run("fehlerfrei", 1, &a);
    int rb = run("untaetig", 0, &b);
    fprintf(stderr, "[bankhack] SELBSTTEST: fehlerfrei -> Ergebnis %d nach %.2f s; "
                    "untaetig -> Ergebnis %d nach %.2f s\n", ra, a, rb, b);
}

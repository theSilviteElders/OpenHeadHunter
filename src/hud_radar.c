/* hud_radar.c — see hud_radar.h. */

#include "video_mode.h"
#include "hud_radar.h"
#include "hud_space.h"
#include "config.h"
#include "camera.h"
#include "map_hud.h"
#include "hud_gauge.h"
#include "hero_input.h"
#include "enemy_freeze.h"
#include "ui_text.h"
#include "ahf_manager.h"
#include "object.h"
#include "asb_vm.h"
#include "asb_level.h"
#include "kamui2.h"
#include "pvr_texture.h"
#include "aob_loader.h"
#include "asw_loader.h"
#include "game_mode.h"

#include <GL/gl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The six sprites FUN_8c0b2310 builds, in its own order. */
enum {
    SPR_JACK = 0,       /* the player blip                     */
    SPR_JAM,            /* jamming / interference overlay      */
    SPR_SCAN,           /* the sweep / background disc         */
    SPR_TEXT,           /* frame + labels                      */
    SPR_TARGET,         /* one per plotted contact             */
    SPR_LOCATION,       /* location marker                     */
    SPR_COUNT
};

static const char *SPRITE_NAMES[SPR_COUNT] = {
    "RADAR_JACK", "HUD_RADAR_JAM", "RADAR_SCAN",
    "HUD_RADAR_TEXT", "RADAR_TARGET", "RADAR_LOCATION"
};

/* ------------------------------------------------------------------ */
/* Every radar sprite is a MODEL, not a plain quad                      */
/*                                                                      */
/* Each name below has BOTH a `<LEVEL>\TEXTURE\HUD\<NAME>.PVR` and a    */
/* `<LEVEL>\OBJECT\HUD\<NAME>.AOB`. This file used to load only the     */
/* texture and stretch it across one full-UV quad. Measured over all    */
/* six models, that is wrong for four of them:                          */
/*                                                                      */
/*   RADAR_JACK      UV 0.219..0.750 -- the blip art occupies just the  */
/*                   middle of a 32x32 sheet, so drawing 0..1 wastes    */
/*                   most of the quad on empty texels.                  */
/*                   CORRECTED 2026-08-06: this used to say the 0..1    */
/*                   quad "also shows the magenta overspill around it". */
/*                   There is no magenta in the asset at all -- 86% of  */
/*                   the sheet is alpha 0 over plain grey. The magenta  */
/*                   square that really was on screen came from the PVR */
/*                   decoder's codebook byte-swap, removed in (101).    */
/*                   The UV range here is still right (it is the        */
/*                   model's own data); only that rationale was wrong.  */
/*   HUD_RADAR_JAM   UV u 0..0.180 of the *radar_scan* texture (it has  */
/*                   no .PVR of its own, which is why the port drew     */
/*                   nothing at all), tinted red, stretched over        */
/*                   126x126 -- an interference band.                   */
/*   RADAR_SCAN      NO texture and 17 distinct vertex colours over 12  */
/*                   strips forming a quarter sector. It is a shaded    */
/*                   sweep wedge, not a textured disc.                  */
/*   HUD_RADAR_TEXT  a 4-row atlas whose two-row-split words the model  */
/*                   reassembles side by side (see below).              */
/*   RADAR_TARGET    UV 0.0005..0.9995 -- full sheet, the old quad was  */
/*                   geometrically correct for this one. Its COLOUR was */
/*                   not: see the contact loop, it drew nothing at all. */
/*   RADAR_LOCATION  same UVs, but it has no .PVR under its own name in */
/*                   any of the 94 archives -- its model names          */
/*                   `radar_target_off`, i.e. it is the INACTIVE state  */
/*                   of a contact blip, not a place marker. Resolved by */
/*                   the model-named-texture fallback in init.          */
/*                                                                      */
/* For HUD_RADAR_TEXT specifically: the sheet holds four 12-pixel rows, */
/* "DANG", "ER", "WARN", "ING". A word too wide for 64 texels is stored */
/* split across two rows, and the model puts it back together. Drawing  */
/* the atlas whole stacks all four rows -- the "DANG/ER/WARN/ING" pile. */
/* Its three objects (danger_yellow, warning_yellow, danger_red) are    */
/* alternative states; each quad's width in model units equals its UV   */
/* width in texels exactly, which is what makes the pairing a reading   */
/* rather than a guess.                                                 */
/*                                                                      */
/* So: load each model, keep its strip corners as the parser produced   */
/* them, and draw those. A sprite with no model falls back to the quad. */
/* ------------------------------------------------------------------ */

#define SPR_MAX_STATES  4
#define SPR_MAX_CORNERS 64
#define SPR_MAX_STRIPS  16

typedef struct {
    char     name[64];
    int      corner_count;
    float    x[SPR_MAX_CORNERS], y[SPR_MAX_CORNERS];
    float    u[SPR_MAX_CORNERS], v[SPR_MAX_CORNERS];
    uint32_t argb[SPR_MAX_CORNERS];   /* per strip corner, SIND's third u16 */
    int      strip_count;
    uint8_t  strip_len[SPR_MAX_STRIPS];
    int      textured;                /* 0 = vertex colours only (RADAR_SCAN) */
    AobCola *cola;                    /* (1701) the object's own one-colour COLA bank */
    int      uvi[SPR_MAX_CORNERS];    /* (1905) the corners' UV index in the model, for a UVAN block */
    uint32_t cola_argb;
} SpriteMesh;

typedef struct {
    SpriteMesh state[SPR_MAX_STATES];
    int        count;
    float      hw, hh;                /* half-extent in model units */
    /* The texture the model's own SURF/TEXT tag names, which is NOT always
     * "<sprite>.pvr" -- see the fallback in hud_radar_init(). */
    char       texname[64];
    /* (736) Die Mischart der ersten texturierten Oberflaeche, aus dem
     * `ADDI`-Tag des Modells (aob_loader.h, `surf_additive`).  -1 = noch
     * nicht gelesen. */
    int        additive;
    /* (737) Die Abtastung aus dem `FILT`-Tag: 1 = BILI, 0 = NONE/kein Tag
     * (Punkt).  Wie `additive` aus der ersten texturierten Oberflaeche. */
    int        filter;
} SpriteModel;

static SpriteModel  g_model[SPR_COUNT];

/* (1905) The jam picture's running noise, 0x8c0b35fa..0x8c0b3678: while the
 * radar is disturbed its UVAN counter goes up by one a tick (back to 0 at the
 * block's length, 65) and FUN_8c112f1e writes the UVs of that frame.  The port
 * drew the first frame for ever.  HH_RADAR_JAM_STILL=1 = alt. */
static AobUvAnim s_jam_uvan;
static uint8_t  *s_jam_blob;
static void jam_uv_step(float ticks)
{
    static int old = -1, frame = 0; static float acc = 0.0f;
    if (old < 0) { const char *e = getenv("HH_RADAR_JAM_STILL"); old = e && e[0] == '1'; }
    if (old || !s_jam_blob || g_model[SPR_JAM].count <= 0) return;
    acc += ticks;
    while (acc >= 1.0f) { acc -= 1.0f; if (++frame >= s_jam_uvan.frames) frame = 0; }
    float uv[2 * 16]; int idx[16];
    int n = aob_uvan_eval_raw(&s_jam_uvan, s_jam_blob, (float)frame, uv, idx, 16);
    SpriteMesh *st = &g_model[SPR_JAM].state[0];
    for (int k = 0; k < n; k++)
        for (int c = 0; c < st->corner_count; c++)
            if (st->uvi[c] == idx[k]) { st->u[c] = uv[2 * k]; st->v[c] = uv[2 * k + 1]; }
    if (getenv("HH_RADAR_TRACE")) {
        static int last = -1;
        if (frame != last && frame % 8 == 0) fprintf(stderr, "[radar] Stoerbild %d: UV0 (%.3f, %.3f)\n", frame, st->u[0], st->v[0]);
        last = frame;
    }
}

static unsigned int g_tex[SPR_COUNT];
/* Sprites without an alpha channel are RGB555 art on a black field --
 * RADAR_SCAN's noise, RADAR_TARGET's glow and HUD_RADAR_TEXT's lettering
 * are all drawn that way -- so they need additive blending for the black
 * to read as transparent. RADAR_JACK is ARGB4444 and blends normally.
 *
 * (736) Diese Lesung war RICHTIG, aber aus der falschen Quelle: sie fragte
 * das Texturformat. Massgeblich ist das `ADDI`-Tag des Modells, und es
 * sagt hier genau dasselbe -- `RADAR_SCAN`, `RADAR_TARGET`, `HUD_RADAR_JAM`,
 * `RADAR_LOCATION` tragen es, `HUD_RADAR_TEXT` dreimal (je Oberflaeche,
 * es hat drei), und `RADAR_JACK` gar nicht. Die Vorgabe aus `load_sprite()`
 * bleibt nur fuer den Fall, dass gar kein Modell gefunden wird; sobald es
 * da ist, gilt das Tag. Bei den CHECKPOINTS-Icons hat dieselbe Heuristik
 * daneben gelegen und sie rosa gemacht -- siehe todo.md (735). */
static int          g_additive[SPR_COUNT];
static int          g_loaded  = 0;
static int          g_hooked  = 0;

/* API[421] parameters, in DC 640x480 screen space. Defaults match
 * ANGELA_F1.ASB's own call so the radar is sane even if a level never
 * sets them. */
static float g_x = 462.0f, g_y = 35.0f, g_w = 128.0f, g_h = 128.0f;
static float g_scale = 0.05f;
static char  g_floor_label[10] = "";     /* 0x8c25bf5c, API[418] */

static unsigned int g_colors[5];
static int          g_mode  = 1;
/* API[416] / _DAT_8c25ba5c. GROUND-TRUTHED 2026-08-06: this is the radar's
 * MASTER ENABLE, not a text selector. The DC draw routine's first act is
 * `tst r3,r3 ; bt` on it, branching over the entire radar. The port had it
 * gating only the text/jam overlay, which is why those appeared whenever a
 * level switched the radar on. */
static int          g_state = 0;

/* The state overlay's selector: the GLOBAL ALERT LEVEL, _DAT_8c235594.
 *
 * Ground truth (0x8c0b3692..0x8c36de in the draw routine): the value is
 * copied to a scratch global and used as `(value - 1) * 4` -- a 1-based
 * index into the model's object array -- with 0 meaning "draw nothing".
 * Three active values, and the model has exactly three objects:
 *
 *     1 -> warning_yellow   WARNING, yellow
 *     2 -> danger_yellow    DANGER,  yellow
 *     3 -> danger_red       DANGER,  red
 *
 * That 1/2/3 range is confirmed independently at the writer: FUN_8c0591ac
 * stores the value and immediately dispatches on cmp/eq #1 / #2 / #3.
 *
 * _DAT_8c235594 is NOT a radar variable -- 22 readers across the ROM.
 * FUN_8c0591ac recomputes it every frame as the MAX of each active enemy's
 * own alert field (enemy+0x4c8c), falling back to a base level, and the same
 * number drives the adaptive combat-music crossfades and event 0x16
 * ("alert level changed"). See todo.md's adaptive-music row, which had
 * documented that writer without connecting it to this HUD.
 *
 * This port has no enemy alert field and so never raises the level; the
 * overlay is therefore correctly silent rather than showing on every radar
 * switch-on as it used to. hud_radar_set_alert() is the hook for whoever
 * implements the roster scan. */
static int          g_alert = 0;

/* Per-enemy alert levels, and the max-reduction that produces g_alert.
 *
 * FUN_8c0591ac does exactly this on the DC: walk the enemy roster
 * (DAT_8c14b0bc, stride 0x4d3c, count at DAT_8c14b0cc), take the max of each
 * one's enemy+0x4c8c, fall back to a base level when nobody raises it. This
 * port has no enemy array with that field, so entries are registered by
 * object reference from API[186] instead -- same reduction, different
 * container. */
#define ALERT_MAX_ENEMIES 128
static struct { int ref; int level; } g_enemy_alert[ALERT_MAX_ENEMIES];
static int g_enemy_alert_n = 0;

static void alert_reduce(void);

void hud_radar_set_enemy_alert(int ref, int level)
{
    if (level < 0) level = 0;
    if (level > 3) level = 3;
    { static int tr = -1, n = 0, from = -1; if (tr < 0) { tr = getenv("HH_ALERT_TRACE") ? 1 : 0;
        const char *fe = getenv("HH_ALERT_TRACE_FROM"); if (fe) { tr = 1; from = atoi(fe); } }   /* (1800) window */
      if (tr && (from < 0 || (int)kmyGetFrameCount() >= from) && n++ < 60) fprintf(stderr, "[radar] enemy %d alert <- %d (frame %u)\n", ref, level, (unsigned)kmyGetFrameCount()); }
    for (int i = 0; i < g_enemy_alert_n; i++) {
        if (g_enemy_alert[i].ref == ref) { g_enemy_alert[i].level = level; goto reduce; }
    }
    if (g_enemy_alert_n < ALERT_MAX_ENEMIES) {
        g_enemy_alert[g_enemy_alert_n].ref = ref;
        g_enemy_alert[g_enemy_alert_n].level = level;
        g_enemy_alert_n++;
    }
reduce:
    alert_reduce();
}

/* `FUN_8c0591ac` faengt den Rundgang bei `_DAT_8c235598` an, nicht bei 0 --
 * siehe hud_radar.h, `hud_radar_set_alert_floor()`. */
static int g_alert_floor;

static int alert_max(void)
{
    int m = g_alert_floor;
    for (int i = 0; i < g_enemy_alert_n; i++) {
        if (enemy_scene_held(g_enemy_alert[i].ref)) continue;   /* (810) record +0 = 0 */
        if (asb_enemy_out_of_level(asb_enemy_index_for_object(g_enemy_alert[i].ref))) continue;   /* (1719) */
        if (g_enemy_alert[i].level > m) m = g_enemy_alert[i].level;
    }
    return m > 3 ? 3 : m;
}

/* The reduction itself is FUN_8c0591ac's, and that function runs ONCE A
 * FRAME over the roster -- not on every write.  (702): reducing at write
 * time leaked the intermediate levels a directive block sets within one
 * frame (goal Alerted = 3, then category 1) as two events every frame --
 * LICENCE_AA03's VR bikers, 5996 times in 40 s.  The writes only keep the
 * per-enemy level; hud_radar_alert_frame() compares once per frame. */
static void alert_reduce(void) { }

void hud_radar_alert_frame(void)
{
    int m = alert_max();
    if (m != g_alert) {
        /* (641) FUN_8c0591ac's change branch: store, pick the combat-music
         * crossfade (FUN_8c07cba8/FUN_8c07cac4 -- not here), then
         * FUN_8c0dc278(script, 0x16, old, new) to every script.  Eleven
         * handlers in the corpus. */
        int old = g_alert;
        g_alert = m;
        /* (1148) BERICHTIGT: FUN_8c07cba8/FUN_8c07cac4 are not a music
         * crossfade -- they hide/show HUD gauge record 1, the HP widget
         * (0x8c059290..0x8c0592d4, 0x8c059300..0x8c059326): level 2 or 3
         * shows it, 1 or 0 hides it unless the gun is raised past 0.6
         * (ctx+0xfc = 0x8c2e1b10 > 0.6 skips the hide).  The 60 passed to
         * the hide never arrives (FUN_8c07cc50 stores r5, never reads it). */
        if (hud_gauge_rom_rules()) {
            if (m == 2 || m == 3) hud_gauge_show(1, 0);
            else if (!(hero_run_factor() > 0.6f)) hud_gauge_hide(1, 0);
        }
        asb_dispatch_level_event(0x16, (uint32_t)old, (uint32_t)m);
        fprintf(stderr, "[radar] global alert level %d -> %d: event 0x16 (render frame %u)\n", old, m, (unsigned)kmyGetFrameCount());
    }
}

void hud_radar_set_alert_floor(int level)
{
    if (level < 0) level = 0;
    if (level > 3) level = 3;
    g_alert_floor = level;
    alert_reduce();
}

int hud_radar_alert_floor(void) { return g_alert_floor; }

/* Der Boden bleibt: `FUN_8c0591ac` liest ihn bei JEDEM Rundgang neu, und
 * geloescht wird `_DAT_8c235598` nur beim Levelaufbau (0x8c094f90). */
int hud_radar_enemy_alert(int ref)
{
    for (int i = 0; i < g_enemy_alert_n; i++)
        if (g_enemy_alert[i].ref == ref) return g_enemy_alert[i].level;
    return 0;
}

/* Level reset: the DC zeroes _DAT_8c235594 in the roster reset, without
 * the event -- so does this. */
void hud_radar_clear_enemy_alerts(void) { g_enemy_alert_n = 0; g_alert = g_alert_floor; }

/* ------------------------------------------------------------------ */
/* Contact-blip pool. Layout and ground truth: hud_radar.h.             */
/* ------------------------------------------------------------------ */

/* The DC's pool is unbounded -- FUN_8c0b123e post-increments the counter with
 * no check at all, so a script that adds blips in a loop walks off the end.
 * A cap is the safe reading here; 64 is comfortably above anything the corpus
 * asks for (API[417] fires at most a handful per level). */
#define RADAR_BLIP_MAX 64

typedef struct {
    float pos[2];   /* DC +0x00 / +0x08 -- world XZ, point blips only */
    int   kind;     /* DC +0x0c */
    int   id;       /* DC +0x10 */
    int   value;    /* DC +0x14 */
    int   handle;   /* DC +0x18 as an objman slot, -1 = a fixed point */
    int   active;   /* DC +0x1c */
    int   flag;     /* DC +0x20 */
    int   pulse;    /* DC +0x24 -- (1187) the record's own 0..20 pulse counter */
    float pulse_acc;/* port: DC frames not yet counted */
} RadarBlip;

static RadarBlip g_blips[RADAR_BLIP_MAX];
static int       g_blip_n = 0;

/* Whether an object-following blip has ever been added -- see the draw loop's
 * contact-source note. Not a DC field; a record of what this port's script
 * corpus actually delivers. */
static int       g_blip_object_seen = 0;

static RadarBlip *blip_claim(void)
{
    if (g_blip_n >= RADAR_BLIP_MAX) return NULL;
    RadarBlip *b = &g_blips[g_blip_n++];
    memset(b, 0, sizeof(*b));
    b->handle = -1;
    b->active = 1;          /* every constructor writes +0x1c = 1 */
    return b;
}

void hud_radar_blip_add_object(int handle, int id)
{
    RadarBlip *b = blip_claim();
    if (!b) return;
    b->handle = handle;
    b->id     = id;
    g_blip_object_seen = 1;
    static int tr = -1;
    if (tr < 0) tr = getenv("HH_RADAR_TRACE") ? 1 : 0;
    if (tr) fprintf(stderr, "[radar] Objekt-Blip %d: Platz %d, id %d, Gegner %d\n",
                    g_blip_n - 1, handle, id, asb_enemy_index_for_object(handle));
}

void hud_radar_blip_add_id(int id, int value)
{
    RadarBlip *b = blip_claim();
    if (!b) return;
    b->id     = id;
    b->value  = value;
    /* FUN_8c0b110c then scans the entity table for the record whose +0x1c
     * matches and stores it in +0x18. This port has no equivalent of that
     * 0x4d3c-stride table, so the blip stays id-only and draws nothing until
     * something resolves it -- which is honest: an unresolved id has no
     * position, and inventing one would put a contact at the origin. */
}

int hud_radar_blip_add_point(float x, float z, int kind, int flag)
{
    RadarBlip *b = blip_claim();
    if (!b) return -1;
    b->pos[0] = x;
    b->pos[1] = z;
    b->kind   = kind;
    b->flag   = flag;
    if (getenv("HH_RADAR_TRACE"))
        fprintf(stderr, "[radar] Punkt-Blip %d: (%.0f, %.0f) Farbe %08x Art %d\n", g_blip_n - 1, x, z, (unsigned)kind, flag);
    return g_blip_n - 1;
}

void hud_radar_blip_set_active(int index, int on)
{
    if (index < 0 || index >= g_blip_n) return;
    g_blips[index].active = on ? 1 : 0;
}

void hud_radar_blip_remove(int id)
{
    /* FUN_8c0b1388 verbatim, including its loop shape: it decrements the count
     * and copies the last record's +0x10/+0x14 down -- only those two fields,
     * not the whole 0x28 bytes. So on the DC a removal leaves the moved blip
     * with the *removed* one's position, object pointer and flags. That looks
     * like a bug in the original, and it is transcribed rather than corrected,
     * because "the port is right and the DC is wrong" is a claim that needs
     * evidence and there is none here: with 1 corpus call site for API[414]
     * nothing exercises it either way. Copying only the two fields keeps the
     * port and the ROM saying the same thing. */
    for (int i = 0; i < g_blip_n; i++) {
        if (g_blips[i].id != id) continue;
        g_blip_n--;
        g_blips[i].id    = g_blips[g_blip_n].id;
        g_blips[i].value = g_blips[g_blip_n].value;
    }
}

void hud_radar_blips_reset(void) { g_blip_n = 0; g_blip_object_seen = 0; g_floor_label[0] = 0; }
int  hud_radar_blip_count(void) { return g_blip_n; }

/* ---- Radar jamming (_DAT_8c25bf54 / _DAT_8c25bfb8) -----------------
 *
 * GROUND-TRUTHED 2026-08-06 by literal-scanning both addresses and
 * classifying every pool load by its following instruction. This replaces
 * the note that used to sit at the draw site saying only "it needs a fade
 * float, not a boolean" -- true, but it never said what drives the float.
 *
 *   _DAT_8c25bf54  the fade level. 1.0 = clear, 0.0 = fully jammed.
 *   _DAT_8c25bfb8  a SUPPRESSION flag: 0 = jamming allowed, 1 = off.
 *
 * Per frame, inside the draw routine FUN_8c0b2758 (0x8c0b3560):
 *
 *     if (alert_level == 3 && suppress == 0) v -= 0.01f;
 *     else                                   v += 0.01f;
 *     clamp(v, 0.0f, 1.0f);
 *
 * Both branches are literally `fsub`/`fadd` against the same constant
 * (0x8c0b35c0 and 0x8c0b36fc both hold 0.01f) followed by a clamp against
 * `fldi0` / `fldi1` -- so a full transition takes 100 frames either way.
 * Ghidra renders the condition verbatim at FUN_8c0b2758.c:1760:
 *
 *     if ((_DAT_8c235594 == 3) && (_DAT_8c25bfb8 == 0)) {
 *
 * So the radar degrades to static whenever the GLOBAL ALERT LEVEL reaches
 * 3 -- full combat -- and recovers smoothly when it drops. It is a combat
 * effect, not an equipment or level-scripted one.
 *
 * Both writers of the fade store `fldi1` (1.0) -- FUN_8c0b136a is a
 * four-instruction "clear the jamming" reset, and the radar setup
 * FUN_8c0b1434 does the same plus `suppress = 0` -- confirming 1.0 is the
 * resting state and matching the alpha formula at 0x8c0b3644,
 * `alpha = (1.0 - v) * 255`, which is why the DC can draw the sprite
 * unconditionally every frame and have it be invisible at rest.
 *
 * Suppression has exactly one setter, FUN_8c0b37c4 (`_DAT_8c25bfb8 = 1;`
 * and nothing else), with exactly one caller: FUN_8c01c040, the Aquadome
 * Gladiator boss director (its own string literals are `Aquadome_`,
 * `Gladiator_Bolt`, `Ps_Bolt_01/02`, `Bolt_FX`). That fight turns the
 * jamming off deliberately -- so hud_radar_set_jam_suppressed() is the
 * hook for a boss-encounter port, not a general toggle. No ASB API
 * reaches any of this: a scan of all 619 table entries finds none
 * pointing into the radar module's address range at all. */
static float g_jam          = 1.0f;   /* _DAT_8c25bf54 */
static int   g_jam_suppress = 0;      /* _DAT_8c25bfb8 */

void hud_radar_set_jam_suppressed(int suppressed) { g_jam_suppress = !!suppressed; }
float hud_radar_get_jam(void) { return g_jam; }

static float g_sweep = 0.0f;   /* radar_scan rotation, radians */

/* ------------------------------------------------------------------ */
/* Asset loading                                                       */
/* ------------------------------------------------------------------ */

/* HUD sprites are per-level: `<something>\TEXTURE\HUD\<NAME>.PVR` inside
 * the archive that is open. Match on the basename so the level prefix
 * does not matter. */
static unsigned int load_sprite(const char *basename, int *out_additive)
{
    char want[128];
    snprintf(want, sizeof(want), "%s.pvr", basename);
    int wlen = (int)strlen(want);

    int n = game_ahf_entry_count();
    for (int i = 0; i < n; i++) {
        const char *p = game_ahf_entry_path(i);
        if (!p) continue;
        int plen = (int)strlen(p);
        if (plen < wlen) continue;
        if (strcasecmp(p + plen - wlen, want) != 0) continue;
        if (!game_ahf_find_entry(p)) continue;
        const void *data = game_ahf_entry_data();
        int          len = game_ahf_entry_size();
        if (!data || len <= 0) continue;
        unsigned int t = pvr_upload_texture((const unsigned char *)data, len);
        if (t) {
            if (out_additive)
                *out_additive = !pvr_has_alpha((const unsigned char *)data, len);
            return t;
        }
    }
    return 0;
}

/* Pull one sprite's real geometry out of its .AOB.
 *
 * One SpriteMesh per surface (HUD_RADAR_TEXT has three, everything else one),
 * keeping the strip corners exactly as the parser produced them: position
 * from `indices`, UV from `uv_indices`, colour from `argb_indices` -- the
 * SIND triple's own per-corner pairing (see aob_loader.h's SIND invariant).
 * That pairing is the whole reason the split words line up and the sweep
 * wedge's gradient survives.
 *
 * Failure is not fatal: count stays 0 and the caller falls back to the
 * full-texture quad, which is wrong for four of the six but no worse than
 * what this file did before. */
static void load_sprite_model(int spr, const char *basename)
{
    SpriteModel *sm = &g_model[spr];
    sm->count = 0;
    sm->hw = sm->hh = 0.0f;
    sm->texname[0] = 0;
    sm->additive = -1;
    sm->filter   = -1;

    char want[128];
    snprintf(want, sizeof(want), "%s.aob", basename);
    int wlen = (int)strlen(want);

    const char *found = NULL;
    int n = game_ahf_entry_count();
    for (int i = 0; i < n; i++) {
        const char *p = game_ahf_entry_path(i);
        if (!p) continue;
        int plen = (int)strlen(p);
        if (plen < wlen) continue;
        if (strcasecmp(p + plen - wlen, want) == 0) { found = p; break; }
    }
    if (!found) return;

    AOBModel *m = (AOBModel *)malloc(sizeof(AOBModel));
    if (!m) return;
    /* (405) `aob_load()` meldet jetzt "geparst", nicht "hat Geometrie" --
     * hier wird Geometrie gebraucht (die Schleife darunter bildet eine
     * Huelle ueber die Vertices und lieferte bei einem leeren Modell
     * +-1e30). */
    if (!aob_load(found, m) || m->vertex_count == 0) { aob_morph_free(m); free(m); return; }

    float minx = 1e30f, maxx = -1e30f, miny = 1e30f, maxy = -1e30f;

    /* First surface that names a texture wins; all six radar models use a
     * single sheet each. */
    for (int si = 0; si < m->surface_count; si++) {
        if (m->surf_texture[si][0]) {
            snprintf(sm->texname, sizeof(sm->texname), "%s", m->surf_texture[si]);
            sm->additive = m->surf_additive[si] ? 1 : 0;   /* (736) */
            sm->filter   = m->surf_filter[si]   ? 1 : 0;   /* (737) */
            break;
        }
    }
    if (sm->additive < 0 && m->surface_count > 0) {
        sm->additive = m->surf_additive[0] ? 1 : 0;
        sm->filter   = m->surf_filter[0]   ? 1 : 0;
    }

    for (int si = 0; si < m->surface_count && sm->count < SPR_MAX_STATES; si++) {
        int corners = m->surf_idx_count[si];
        if (corners <= 0 || corners > SPR_MAX_CORNERS) continue;

        SpriteMesh *st = &sm->state[sm->count];
        memset(st, 0, sizeof(*st));

        int node = m->surf_obj_node[si];
        if (node >= 0 && node < m->node_count)
            snprintf(st->name, sizeof(st->name), "%s", m->nodes[node].name);
        st->textured = (m->surf_texture[si][0] != '\0');

        int base = m->surf_idx_start[si];
        int ok = 1;
        for (int c = 0; c < corners; c++) {
            int vi = m->indices[base + c];
            if (vi < 0 || vi >= m->vertex_count) { ok = 0; break; }
            st->x[c] = m->vertices[vi].x;
            st->y[c] = m->vertices[vi].y;

            int ui = m->uv_indices[base + c];
            st->uvi[c] = ui;
            if (ui >= 0 && ui < m->uv_count) {
                st->u[c] = m->uvs[ui].u;
                st->v[c] = m->uvs[ui].v;
            }

            /* Per-corner colour where the model has one (RADAR_SCAN's
             * gradient), else the surface colour (HUD_RADAR_TEXT's
             * yellow/red, HUD_RADAR_JAM's red). */
            int ai = m->argb_indices[base + c];
            st->argb[c] = (m->has_explicit_argb && ai >= 0 && ai < m->argb_count)
                        ? m->argb_table[ai] : m->surf_argb[si];

            if (st->x[c] < minx) minx = st->x[c];
            if (st->x[c] > maxx) maxx = st->x[c];
            if (st->y[c] < miny) miny = st->y[c];
            if (st->y[c] > maxy) maxy = st->y[c];
        }
        if (!ok) continue;

        st->corner_count = corners;
        st->strip_count  = m->surf_strip_count[si];
        if (st->strip_count > SPR_MAX_STRIPS) st->strip_count = SPR_MAX_STRIPS;
        for (int k = 0; k < st->strip_count; k++)
            st->strip_len[k] = m->surf_strip_lens[si][k];

        /* (1701) HUD_RADAR_TEXT pulses through its COLA: yellow 12 in, 12
         * held, 12 out to black, 24 dark; red 8/12/8/12.  The sheet is
         * additive, so black is invisible.  The bank outlives the model. */
        for (int k = 0; k < m->cola_count; k++) {
            AobCola *c = &m->colas[k];
            if (c->nd != node + 1 || c->width != 1 || !c->rows || st->cola) continue;
            AobCola *own = (AobCola *)malloc(sizeof *own);
            if (!own) break;
            *own = *c; c->rows = NULL;
            st->cola = own; st->cola_argb = own->rows[0];
        }
        if (getenv("HH_RADAR_TRACE") && st->cola)
            fprintf(stderr, "[radar] %s Zustand %d '%s': COLA %d Zeilen, %08x %08x %08x\n", basename, sm->count, st->name,
                    st->cola->states, st->cola->rows[0], st->cola->rows[1], st->cola->rows[st->cola->states - 1]);
        sm->count++;
    }
    if (spr == SPR_JAM && m->uvan_count > 0 && m->uvan_blob) {   /* (1905) */
        free(s_jam_blob);
        s_jam_uvan = m->uvan[0]; s_jam_blob = m->uvan_blob; m->uvan_blob = NULL;
    }

    if (getenv("HH_RADAR_EXTENT"))   /* (1446) wo liegt der Ursprung des Modells? */
    {
        fprintf(stderr, "[radar] Modell %d: x %.1f..%.1f  y %.1f..%.1f, Ecken:", spr, minx, maxx, miny, maxy);
        for (int q = 0; q < sm->count; q++)
            for (int c = 0; c < sm->state[q].corner_count && c < 24; c++) fprintf(stderr, " %08x", sm->state[q].argb[c]);
        for (int q = 0; q < sm->count; q++) {
            fprintf(stderr, "\n[radar]   Zustand %d: %d Ecken, Streifen", q, sm->state[q].corner_count);
            for (int k = 0; k < sm->state[q].strip_count; k++) fprintf(stderr, " %d", sm->state[q].strip_len[k]);
            for (int c = 0; c < sm->state[q].corner_count; c++) fprintf(stderr, "%s(%.1f,%.1f)", c % 6 ? " " : "\n[radar]    ", sm->state[q].x[c], sm->state[q].y[c]);
        }
        fprintf(stderr, "\n");
    }
    if (sm->count > 0 && maxx > minx && maxy > miny) {
        sm->hw = (maxx - minx) * 0.5f;
        sm->hh = (maxy - miny) * 0.5f;
    }

    aob_morph_free(m); free(m);
}

/* ------------------------------------------------------------------ */
/* Drawing                                                             */
/* ------------------------------------------------------------------ */

static void unpack_color(unsigned int c, float rgba[4])
{
    rgba[0] = (float)((c >> 16) & 0xff) / 255.0f;
    rgba[1] = (float)((c >>  8) & 0xff) / 255.0f;
    rgba[2] = (float)( c        & 0xff) / 255.0f;
    rgba[3] = (float)((c >> 24) & 0xff) / 255.0f;
}


/* (737) Die Abtastung je Sprite ans Texturobjekt: das `FILT`-Tag des
 * Modells entscheidet, ohne Tag gilt Punkt (aob_loader.h). */
static void bind_filter(int spr)
{
    GLint f = (g_model[spr].filter > 0) ? GL_LINEAR : GL_NEAREST;
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, f);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, f);
}

/* One textured quad, centred on (cx,cy), rotated by `rot` radians. */
static void quad(int spr, float cx, float cy, float half_w, float half_h,
                 float rot, const float rgba[4])
{
    unsigned int tex = g_tex[spr];
    if (!tex) return;
    glBindTexture(GL_TEXTURE_2D, tex);
    bind_filter(spr);
    glBlendFunc(GL_SRC_ALPHA, g_additive[spr] ? GL_ONE : GL_ONE_MINUS_SRC_ALPHA);
    glColor4f(rgba[0], rgba[1], rgba[2], rgba[3]);

    float c = cosf(rot), s = sinf(rot);
    const float ox[4] = { -half_w,  half_w, half_w, -half_w };
    const float oy[4] = { -half_h, -half_h, half_h,  half_h };
    /* U ran right-to-left here until 2026-08-03, to cancel a mirror the PVR
     * decoder applied to every texture (the "REGNAD GNINRAW" symptom). That
     * mirror is gone -- pvr_texture.c's twiddle write-back did a 90 deg
     * rotation where PowerVR2 wants a plain transpose -- so U is now normal
     * left-to-right. See twiddle_dst_index(). */
    const float u [4] = { 0.0f, 1.0f, 1.0f, 0.0f };
    const float v [4] = { 0.0f, 0.0f, 1.0f, 1.0f };

    glBegin(GL_QUADS);
    for (int i = 0; i < 4; i++) {
        glTexCoord2f(u[i], v[i]);
        glVertex2f(cx + ox[i] * c - oy[i] * s,
                   cy + ox[i] * s + oy[i] * c);
    }
    glEnd();
}

/* Draw a sprite from its model: the strips, scaled so the model's own extent
 * spans 2*half_w, centred on (cx,cy) and rotated by `rot`.
 *
 * Scale is uniform from the model's half-WIDTH, so the model's aspect is
 * preserved. The old quad path took independent half_w/half_h from the
 * caller, which squashed anything whose art was not square -- the state
 * overlay is 96x12 and was being drawn into a 2:1 box.
 *
 * Returns 0 if there is no model for this sprite, so the caller can fall
 * back to the quad. */
/* `tint`: 0 = take RGB from the model (the normal case -- see the colour
 * comment in the strip loop), non-zero = take RGB from `rgba` instead.
 * Only the contact blips pass 1: their model carries 0xFF000000, and the DC
 * does not modulate by it either -- it looks the colour up per contact. */
static int draw_mesh(int spr, int state, float cx, float cy, float half_w,
                     float rot, const float rgba[4], int tint)
{
    const SpriteModel *sm = &g_model[spr];
    if (sm->count <= 0 || sm->hw <= 0.0f) return 0;
    if (state < 0) state = 0;
    if (state >= sm->count) state = sm->count - 1;
    const SpriteMesh *st = &sm->state[state];
    if (st->corner_count <= 0) return 0;

    /* RADAR_SCAN's wedge carries no texture at all -- 17 vertex colours and
     * an empty texture name -- so it must be drawn untextured rather than
     * having the noise sheet stretched over it. */
    unsigned int tex = st->textured ? g_tex[spr] : 0;
    if (st->textured && !tex) return 0;

    if (tex) {
        glEnable(GL_TEXTURE_2D);
        glBindTexture(GL_TEXTURE_2D, tex);
        bind_filter(spr);
        glBlendFunc(GL_SRC_ALPHA, g_additive[spr] ? GL_ONE : GL_ONE_MINUS_SRC_ALPHA);
    } else {
        glDisable(GL_TEXTURE_2D);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE);   /* a glow, like the sheet it replaces */
    }

    float s = half_w / sm->hw;
    float cr = cosf(rot), sr = sinf(rot);

    /* (1446) RADAR_SCAN's strips run (0, A, B, 0, C, D, 0): every other
     * triangle covers the one before it with the opposite winding, and the
     * single triangles fill exactly the gaps the counter-clockwise ones
     * leave.  The PVR culls one winding, so each part of the wedge is
     * added ONCE; drawn two-sided it came out ~2.5x too bright (+70 instead
     * of at most +27 for 0x1b1e22).  Model +Y up and the overlay's +Y-down
     * ortho cancel, so GL sees the model's own winding: keep CCW.
     * HH_RADAR_SCAN_CULL_OLD=1 = two-sided again. */
    static int cull_old = -1;
    if (cull_old < 0) { const char *e = getenv("HH_RADAR_SCAN_CULL_OLD"); cull_old = (e && e[0] == '1'); }
    int cull = (spr == SPR_SCAN && !cull_old);
    GLboolean cull_was = glIsEnabled(GL_CULL_FACE);
    GLint face_was = GL_BACK, front_was = GL_CCW;
    if (cull) {
        glGetIntegerv(GL_CULL_FACE_MODE, &face_was); glGetIntegerv(GL_FRONT_FACE, &front_was);
        glEnable(GL_CULL_FACE); glCullFace(GL_BACK); glFrontFace(GL_CCW);
    }

    int c = 0;
    for (int k = 0; k < st->strip_count; k++) {
        int len = st->strip_len[k];
        if (len < 3 || c + len > st->corner_count) break;
        glBegin(GL_TRIANGLE_STRIP);
        for (int i = 0; i < len; i++, c++) {
            /* Colour is the model's own, NOT the script's radar colours.
             * The three HUD_RADAR_TEXT states are 0xFFFFF900 / 0xFFFFF300 /
             * 0xFFFF0700 -- yellow, yellow, red -- matching their object
             * names exactly, and that colour is the ONLY thing separating
             * danger_yellow from danger_red. Modulating by g_colors[4] was
             * tried and turned the yellow green. g_colors[4] has no claim
             * on it either: api_420's writeup records the DC forwarding
             * only three of the five ints it pops. Alpha still comes from
             * the caller so a script fade works. */
            uint32_t a = st->argb[c];
            if (tint)
                glColor4f(rgba[0], rgba[1], rgba[2], rgba[3]);
            else
                glColor4f((float)((a >> 16) & 0xff) / 255.0f,
                          (float)((a >>  8) & 0xff) / 255.0f,
                          (float)( a        & 0xff) / 255.0f,
                          rgba[3]);
            if (tex) glTexCoord2f(st->u[c], st->v[c]);
            float mx = st->x[c] * s, my = st->y[c] * s;
            /* Model +Y is up, the overlay's ortho has +Y down. */
            glVertex2f(cx + mx * cr - my * sr,
                       cy - (mx * sr + my * cr));
        }
        glEnd();
    }
    if (cull) {
        glCullFace((GLenum)face_was); glFrontFace((GLenum)front_was);
        if (!cull_was) glDisable(GL_CULL_FACE);
    }

    if (!tex) glEnable(GL_TEXTURE_2D);
    return 1;
}

/* (1338) FUN_8c0b1aac, a point contact (API[422] and the bomb chapter's
 * target, FUN_8c0b12e8 records), raw 0x8c0b1aac..0x8c0b1d06:
 *   with its third argument set (FUN_8c0b2758 passes 1; FUN_8c0b1eec, the
 *   enemy path, is called with 0 there) and fewer than 30 queued arrows
 *   (DAT_8c151bd0): the segment from the radar centre (0x8c25ba8c/90 =
 *   rect x + w/2, y + h/2) to the contact is tested against the four edges
 *   of the rect inset by DAT_8c151bcc = 2 (0x8c25bf84, 4 x vec3, written by
 *   FUN_8c0b1888 / FUN_8c0b1434: (x+2, y+2), (x+w-2, y+2), (x+w-2, y+h-2),
 *   (x+2, y+h-2)) through FUN_8c0964da.  On a crossing P:
 *     kind 2: nothing at all;
 *     else d = (P - centre) set to length 8 (FUN_8c0a805c, 0x8c0b1c68 = 8.0),
 *          n = (-d.y, d.x) set to length 4 (0x8c0b1c70 = 4.0), and the
 *          triangle P, P - d - n, P - d + n is queued in colour r4 (0x38-byte
 *          records at 0x8c25b3cc) -- the sprite is not drawn.
 *   No crossing: the sprite (kind 1 radar_target, 2 radar_location).
 * The queue is drawn by FUN_8c0b2758 later in the pass (FUN_8c017614, alpha
 * from 0x8c0b3318) and emptied.  The port's old pass culled such a contact
 * at the radius instead; HH_RADAR_EDGE=0 = that again. */
#define EDGE_MAX 30
static float g_edge[EDGE_MAX][7];   /* 3 x (x, y) + packed nothing; colour separate */
static float g_edge_col[EDGE_MAX][4];
static int   g_edge_n;

static int edge_on(void)
{
    static int v = -1;
    if (v < 0) { const char *e = getenv("HH_RADAR_EDGE"); v = !(e && e[0] == '0'); }
    return v;
}

/* returns 1 when the contact sits inside (the caller draws its sprite) */
static int point_contact_edge(float cx, float cy, float rx, float ry, float rw, float rh,
                              float sx, float sy, float px, float py, int kind, const float col[4])
{
    float hx = rw * 0.5f - 2.0f * sx, hy = rh * 0.5f - 2.0f * sy;
    float dx = px - cx, dy = py - cy;
    if (fabsf(dx) <= hx && fabsf(dy) <= hy) return 1;
    if (kind == 2 || g_edge_n >= EDGE_MAX) return 0;
    float t = 1.0f;
    if (fabsf(dx) > hx) t = hx / fabsf(dx);
    if (fabsf(dy) * t > hy) t = hy / fabsf(dy);
    float qx = cx + dx * t, qy = cy + dy * t;
    float l = sqrtf(dx * dx + dy * dy);
    if (l < 1e-6f) return 0;
    float ux = dx / l, uy = dy / l;
    float ddx = ux * 8.0f * sx, ddy = uy * 8.0f * sy;
    float nx = -uy * 4.0f * sx, ny = ux * 4.0f * sy;
    float *e = g_edge[g_edge_n];
    e[0] = qx; e[1] = qy;
    e[2] = qx - ddx - nx; e[3] = qy - ddy - ny;
    e[4] = qx - ddx + nx; e[5] = qy - ddy + ny;
    memcpy(g_edge_col[g_edge_n], col, sizeof g_edge_col[0]);
    g_edge_n++;
    (void)rx; (void)ry;
    return 0;
}

static void edge_flush(void)
{
    if (!g_edge_n) return;
    glDisable(GL_TEXTURE_2D);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glBegin(GL_TRIANGLES);
    for (int i = 0; i < g_edge_n; i++) {
        glColor4fv(g_edge_col[i]);
        glVertex2f(g_edge[i][0], g_edge[i][1]);
        glVertex2f(g_edge[i][2], g_edge[i][3]);
        glVertex2f(g_edge[i][4], g_edge[i][5]);
    }
    glEnd();
    glEnable(GL_TEXTURE_2D);
    static int said = 0;
    if ((said++ % 300) == 0 && getenv("HH_RADAR_TRACE"))
        fprintf(stderr, "[radar] Randpfeil: %d, erster (%.0f, %.0f) (%.0f, %.0f) (%.0f, %.0f) Farbe %.2f %.2f %.2f %.2f\n", g_edge_n,
                g_edge[0][0], g_edge[0][1], g_edge[0][2], g_edge[0][3], g_edge[0][4], g_edge[0][5],
                g_edge_col[0][0], g_edge_col[0][1], g_edge_col[0][2], g_edge_col[0][3]);
    g_edge_n = 0;
}


/* (1161) G_8c25bfb4: copied from the persistent option 0x8c151bd4 by the
 * radar reset (0x8c0b15c6), so it survives a level change -- here simply a
 * file static that no reset touches. */
static int g_static;
void hud_radar_set_static(int on) { g_static = on ? 1 : 0; }
int  hud_radar_static(void)       { return g_static; }

/* (1902) FUN_8c0b1aac 0x8c0b1d06..0x8c0b1d66, a contact inside the box, by the
 * record's kind (+0x20): 0 = FUN_8c0b19e8, a plain 4 x 4 square in the contact's
 * colour (what an object contact has) -- its alpha is steady, no pulse: the
 * colour carries (int)(1 - 0x8c25bf54) * 255 (0x8c0b3068), FUN_8c091050 ORs the
 * caller's 128 into it (0x8c09108c), so 128, and 255 when fully jammed (1903);
 * 1 = radar_target, 2 = radar_location,
 * drawn by FUN_8c0c57ec at 1:1 in the MODEL's colour, which its COLA bank
 * moves (0x8c0c58fc) -- the script's colour only tints the edge arrow.  The
 * port drew radar_target at half size in the contact's colour for all three.
 * HH_RADAR_CONTACT_OLD=1 = alt.  Returns 0 when the caller has to draw. */
static int draw_contact(int kind, float x, float y, float sx, float sy, const float col[4])
{
    static int old = -1;
    if (old < 0) { const char *e = getenv("HH_RADAR_CONTACT_OLD"); old = e && e[0] == '1'; }
    if (old) return 0;
    if (kind != 1 && kind != 2) {
        glDisable(GL_TEXTURE_2D);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glColor4f(col[0], col[1], col[2], g_jam <= 0.0f ? 1.0f : 128.0f / 255.0f);
        glBegin(GL_QUADS);
            glVertex2f(x - 2.0f * sx, y - 2.0f * sy); glVertex2f(x + 2.0f * sx, y - 2.0f * sy);
            glVertex2f(x + 2.0f * sx, y + 2.0f * sy); glVertex2f(x - 2.0f * sx, y + 2.0f * sy);
        glEnd();
        glEnable(GL_TEXTURE_2D);
        return 1;
    }
    int spr = kind == 1 ? SPR_TARGET : SPR_LOCATION;
    if (g_model[spr].count <= 0) return 0;
    SpriteMesh *st = &g_model[spr].state[0];
    if (st->cola) {
        st->cola->sink = &st->cola_argb;
        asw_cola_eval_sink(st->cola);
        for (int c = 0; c < st->corner_count; c++) st->argb[c] = st->cola_argb;
    }
    static const float white[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
    return draw_mesh(spr, 0, x, y, g_model[spr].hw * (sx < sy ? sx : sy), 0.0f, white, 0);
}

static int   s_rom_alpha;   /* (1178) */
static float s_pulse = 1.0f, s_pulse_c;
static float s_my = 1.0f;   /* (1175) */
static int   s_rom2d;
void hud_radar_draw(void)
{
    if (!game_mode_world_hud()) return;      /* (841) FUN_8c04ddb4: flag 0x40, no letterbox */
    /* (448) Waehrend einer `.ACM`-Cutscene blendet die Konsole das HUD aus --
     * siehe kmySetOverlaySuppress(). */
    if (kmyOverlaySuppressed()) return;
    /* Master enable, ground-truthed: the DC's draw routine tests
     * _DAT_8c25ba5c first and branches over everything. */
    if (!g_loaded) return;

    /* HH_RADAR_SHOW forces the radar on (1) or off (0); unset leaves the
     * script's own mode/state alone. Added 2026-08-20 as the CONTROL SURFACE
     * for headless verification, and the first thing it did was overturn a
     * wrong conclusion of mine: a screenshot pair taken with and without
     * HH_RADAR_SHOW=1 differed in 1 of 12288 samples, which read as "the radar
     * draws nothing" -- until the probe showed mode=4 state=1 in BOTH runs,
     * because a level script had already turned it on. The env variable had
     * changed nothing, so the "control" was a second copy of the experiment.
     *
     * With a real control (HH_RADAR_SHOW=0), the same pair differs in 7952 of
     * 230400 samples over x980..1244 y60..392 -- the radar rect plus the text
     * strip below it. The radar renders. Mean brightness inside the box is 17
     * with it and 0 without, and 97 samples exceed 420, which is the player
     * blip and the contacts.
     *
     * The panel itself being nearly invisible is faithful, not a defect: the
     * level script sets colour 0 to 0x60000000 -- 37% alpha over pure BLACK. */
    {
        static int force = -1;
        if (force < 0) {
            const char *e = getenv("HH_RADAR_SHOW");
            force = (e && e[0] == '1') ? 1 : ((e && e[0] == '0') ? 2 : 0);
        }
        if (force == 2) return;
        if (force == 1) { if (!g_mode) g_mode = 1; if (!g_state) g_state = 1; }
    }

    /* (1322) _DAT_8c25bf50 (API[419], g_mode) gates NOTHING on the DC: its
     * one reader is `tst #1` at 0x8c0b2f7c inside the blip loop, bit 0
     * switching on the extra sprite FUN_8c0b1d8c.  cd1's scripts pass only
     * 4 (68x) and 2 (26x), so that sprite never draws.  The port hid the
     * whole radar on 0; HH_RADAR_MODE_GATE=1 = that old gate. */
    {
        static int old = -1;
        if (old < 0) { const char *e = getenv("HH_RADAR_MODE_GATE"); old = (e && e[0] == '1'); }
        if (old && g_mode == 0) return;
    }
    if (g_state == 0) return;

    /* Four game modes also suppress the radar. GROUND-TRUTHED 2026-08-06;
     * the DC's own gate, FUN_8c0b2758.c:85, is four inequalities against
     * FUN_8c073980() -- 0x17, 10, 0x15, 0xf.
     *
     * These four appear in NO script: API[224]'s corpus only ever passes
     * 0/1/3/5/6/24. Sweeping all 72 callers of the mode writer explains
     * why. Each of the four is set by a wrapper of exactly one shape:
     *
     *     saved = FUN_8c073980();     // save
     *     FUN_8c073870(MODE);         // transient mode
     *     FUN_8c04efe0(0);            // <-- the MAIN FRAME LOOP, nested
     *     FUN_8c073870(saved);        // restore
     *
     * So they are not states the player is in -- they are nested modal
     * loops. The game re-enters its own frame loop with a different mode
     * while a modal screen owns the frame, and the radar (like the rest
     * of the world HUD) is gated off for exactly that span.
     *
     *   10  FUN_8c0a8600  the blocking modal message box -- API[351]
     *       show_modal_message_box, API[352] ...with_panel, API[524]
     *       show_title_card, plus a native caller passing `Font_Big` and
     *       "I must slow him down near the pipes"
     *   15  FUN_8c0a6e7c / FUN_8c0a6fc4 -- API[259], API[260]
     *   23  FUN_8c04b1bc -- API[433]
     *   21  FUN_8c053d2c, a 21-instruction wrapper Ghidra never discovered
     *       as a function; its one caller's enclosing function is likewise
     *       undiscovered, so 21 is the one of the four still unnamed.
     *
     * Nothing in this port opens a modal loop yet, so this gate cannot
     * fire today -- game_mode_get() only ever sees what API[224] passes.
     * It is here because it is the DC's own condition and it costs one
     * comparison; whoever implements a modal message box gets the radar
     * suppression for free rather than having to rediscover it. */
    int gm = game_mode_get();
    if (gm == 23 || gm == 10 || gm == 21 || gm == 15) return;

    ObjectManager *mgr = objman_get_global();
    if (!mgr) return;
    GameObject *player = NULL;
    int ps = asb_get_player_slot();
    if (ps >= 0 && ps < mgr->count) player = mgr->slots[ps];
    if (!player) return;

    int vw = 640, vh = 480;
    kmyGetDisplayRegionSize(&vw, &vh);

    /* The script's rect is in the DC's 640x480 space; scale it to whatever
     * the window actually is rather than pinning it to 640x480. */
    /* (1174) one uniform scale into the centred 4:3 core (hud_space.h) */
    float sx, sy, hox, hoy;
    hud_space2(vw, vh, &sx, &sy, &hox, &hoy);
    float rx = hox + g_x * sx, ry = hoy + g_y * sy;
    float rw = g_w * sx, rh = g_h * sy;
    float cx = rx + rw * 0.5f, cy = ry + rh * 0.5f;
    float radius = (rw < rh ? rw : rh) * 0.5f;

    /* Sweep rotation. GROUND-TRUTHED 2026-08-06, todo.md (104): the DC's own
     * accumulator is _DAT_8c25bf74 -- the gap in the widget-pointer block,
     * which is not a widget at all -- advanced at 0x8c0b328c by the constant
     * at 0x8c0b334c and wrapped at 0x8c0b3350:
     *
     *     inc  = 0.05          (this port had a guessed 0.03, 40% too slow)
     *     wrap = 6.283185482   (2*pi to float precision)
     *
     * Scaled by dt so the rate survives a changed max_fps: the DC ran at 30,
     * which is also this port's default cap, so `dt * 30` is 1.0 in the
     * matching case and the constant transfers unchanged.
     * (1997) added raw once a drawn DC frame, so 25 a second at 50 Hz; same
     * for the contact pulse, the jam fade and its texture steps. */
    g_sweep += 0.05f * (kmyGetDeltaTime() * video_step_rate());
    while (g_sweep > 6.283185482f) g_sweep -= 6.283185482f;

    /* (1160) The DC's radar is CAMERA-up, not hero-up: the floor plan and
     * the contacts turn with 2*pi - camera[0x94] (0x8c0b2ade; contacts via
     * FUN_8c0b2240 with the same angle), and Jack's arrow alone gets
     * (hero yaw - camera yaw) + pi (0x8c0b31b0).  Under the chase camera the
     * two agree; under a fixed CAMS camera the plan stays put and the arrow
     * turns.  The view yaw in the hero's convention is -atan2(target - eye)
     * (measured: hero -1.571, camera atan2 1.571 behind him).
     * HH_RADAR_CAMUP=0 = hero-up, the old way. */
    float yaw = player->rot[1];
    static int camup = -1;
    if (camup < 0) { const char *e = getenv("HH_RADAR_CAMUP"); camup = !(e && e[0] == '0'); }
    if (g_static) yaw = 0.0f;              /* 0x8c0b2b00: angle 0, north up */
    else if (camup) {
        Camera *cam = camera_get_active();
        if (cam) {
            float ddx = cam->target[0] - cam->pos[0], ddz = cam->target[2] - cam->pos[2];
            /* (1175) atan2(view) - pi, not -atan2(view): the two agree only
             * at +-pi/2, which is where (1160) measured (S05_LAB, view along
             * +x). Stern Mansion live from the DC: hero 0.160, camera 3.031
             * behind him; -atan2 turned the plan by pi there and put Jack's
             * arrow upside down. HH_RADAR_VIEW_OLD=1 = -atan2. */
            static int vold = -1;
            if (vold < 0) { const char *e = getenv("HH_RADAR_VIEW_OLD"); vold = (e && e[0] == '1'); }
            if (ddx * ddx + ddz * ddz > 1e-4f)
                yaw = vold ? -atan2f(ddx, ddz) : atan2f(ddx, ddz) - 3.14159265f;
        }
    }
    float cy_ = cosf(-yaw), sy_ = sinf(-yaw);
    /* (1175) The DC's own 2D transform, FUN_8c0b2758 0x8c0b2ade..0x8c0b2cc0
     * with FUN_8c0c5d5a 0x8c0c5dd4..0x8c0c5e90 (sin = 0x8c1246f8, cos =
     * 0x8c1243b8): corners as (x, z), theta = 2*pi - camera[0x94] with
     * camera[0x94] = atan2(view x, view z) (Stern Mansion live: 3.031 for
     * view (38, -345)), screen = centre + k * (dx cos + dz sin, dx sin -
     * dz cos), y down. Against the port's (dx cy - dz sy, dx sy + dz cy)
     * that is cy = cos theta, sy = -sin theta and the y row negated (s_my).
     * The old transform put the floor plan mirrored around Jack (he sat on
     * the left of the Stern Mansion room instead of the right).
     * HH_RADAR_ROM2D=0 = the old transform. */
    {
        static int r2 = -1;
        if (r2 < 0) { const char *e = getenv("HH_RADAR_ROM2D"); r2 = !(e && e[0] == '0'); }
        s_my = 1.0f;
        if (r2) {
            float c = 0.0f;
            if (g_static) c = 0.0f;
            else if (camup) {
                Camera *cam = camera_get_active();
                float ddx = cam ? cam->target[0] - cam->pos[0] : 0.0f, ddz = cam ? cam->target[2] - cam->pos[2] : 0.0f;
                c = (ddx * ddx + ddz * ddz > 1e-4f) ? atan2f(ddx, ddz) : player->rot[1] + 3.14159265f;
            } else c = player->rot[1] + 3.14159265f;        /* hero-up: a camera behind him */
            float th = (g_static ? 0.0f : 6.283185307f - c);
            cy_ = cosf(th); sy_ = -sinf(th); s_my = -1.0f;
            s_rom2d = 1;
        } else s_rom2d = 0;
    }
    {   /* HH_RADAR_YAW_TRACE=1: the view angle against the hero's, every 60 frames */
        static int tr = -1, n = 0;
        if (tr < 0) tr = getenv("HH_RADAR_YAW_TRACE") ? 1 : 0;
        Camera *c = camera_get_active();
        if (tr && (++n % 60) == 0)
            fprintf(stderr, "[radar] Ansicht %.3f Held %.3f Kamera %p pos (%.0f,%.0f,%.0f) Ziel (%.0f,%.0f,%.0f)\n",
                    yaw, player->rot[1], (void *)c, c ? c->pos[0] : 0.0f, c ? c->pos[1] : 0.0f, c ? c->pos[2] : 0.0f,
                    c ? c->target[0] : 0.0f, c ? c->target[1] : 0.0f, c ? c->target[2] : 0.0f);
    }

    glMatrixMode(GL_PROJECTION); glPushMatrix(); glLoadIdentity();
    glOrtho(0, vw, vh, 0, -1, 1);
    glMatrixMode(GL_MODELVIEW);  glPushMatrix(); glLoadIdentity();

    glDisable(GL_DEPTH_TEST);
    glDisable(GL_LIGHTING);
    glDisable(GL_FOG);
    glEnable(GL_TEXTURE_2D);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);

    float col[4];

    /* Backing panel, then the scan grain, then contacts, then the player.
     *
     * Colour 0's DC default is 0x6030a030 -- alpha 0x60 over a dark green.
     * FUN_8c0b1434 (the radar's own per-level reset) hardcodes that plus
     * 0xc0ff9000 and 0xc0a0e8a0 for colours 1 and 2, which is what
     * establishes these as ARGB and the first as a translucent backdrop.
     * RADAR_SCAN is an RGB555 noise field with no alpha of its own, so
     * without a panel underneath it just brightens whatever the camera
     * happens to be looking at. */
    unpack_color(g_colors[0] ? g_colors[0] : 0x6030a030u, col);
    glDisable(GL_TEXTURE_2D);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glColor4f(col[0] * 0.25f, col[1] * 0.25f, col[2] * 0.25f,
              col[3] > 0.0f ? col[3] : 0.6f);
    glBegin(GL_QUADS);
        glVertex2f(rx,      ry);
        glVertex2f(rx + rw, ry);
        glVertex2f(rx + rw, ry + rh);
        glVertex2f(rx,      ry + rh);
    glEnd();
    glEnable(GL_TEXTURE_2D);

    /* (1178) Contact and marker alpha, FUN_8c0b2758:
     *   contacts 0x8c0b2e9a..0x8c0b2f74: a counter per record (+0x24) runs
     *     0..20, +1 a frame; factor c/10 below 10, else 1 - (c - 10)/10 (a
     *     triangle pulse); alpha = G_8c25bf54 (the jam level, 1 at rest)
     *     * factor * 200;
     *   location markers 0x8c0b3242: alpha = G_8c25bf54 * 200.
     * So under full jamming (alert 3) both fade out. One phase for all
     * contacts here -- the DC's counters start per record.
     * HH_RADAR_BLIP_ALPHA_OLD=1 = solid. */
    {
        static int ra = -1;
        if (ra < 0) { const char *e = getenv("HH_RADAR_BLIP_ALPHA_OLD"); ra = !(e && e[0] == '1'); }
        s_rom_alpha = ra;
        s_pulse_c += kmyGetDeltaTime() * video_step_rate();
        while (s_pulse_c > 21.0f) s_pulse_c -= 21.0f;
        float c = floorf(s_pulse_c);
        s_pulse = c < 10.0f ? c / 10.0f : 1.0f - (c - 10.0f) / 10.0f;
    }
    static int order_new = -1;
    if (order_new < 0) { const char *e = getenv("HH_RADAR_ORDER_OLD"); order_new = !(e && e[0] == '1'); }
    if (!order_new) {
        col[3] = 0.35f;   /* the grain is texture, not signal -- keep it faint */
        if (!draw_mesh(SPR_SCAN, 0, cx, cy, radius, g_sweep, col, 0))
            quad(SPR_SCAN, cx, cy, radius, radius, g_sweep, col);
    }

    /* Contact blips. GROUND-TRUTHED 2026-08-06, and this was a real defect:
     * the port drew every contact with the model's own colour, and
     * RADAR_TARGET's model carries 0xFF000000 -- RGB zero -- under additive
     * blending. Black added to anything is nothing, so contacts rendered
     * literally invisible. Measured, not eyeballed: with two contacts
     * confirmed in range at mx=-58/mz=-12 and mx=+12/mz=-51, the brightest
     * pixel in a 9x9 window at each was (65,67,70) and (57,59,62), both
     * DARKER than an empty patch of the same panel (82,86,92), while the
     * player blip read (161,200,164).
     *
     * The DC does not modulate by the model colour here either. It looks the
     * colour up per contact, from a four-entry table indexed by *that
     * contact's own* alert level -- FUN_8c0b2758.c:937:
     *
     *     FUN_8c0b1eec(w, alpha << 0x18 |
     *                     *(uint *)(&DAT_8c25ba68 + *(int *)(enemy + 0x4c8c) * 4), 1, 0)
     *
     * `enemy + 0x4c8c` is the same per-enemy alert field recovered in (97).
     * The table's defaults come from the radar reset FUN_8c0b1434:98-101.
     * Note the progression is white/yellow/yellow/red -- the same shape as
     * HUD_RADAR_TEXT's three states, which corroborates the 0..3 alert scale
     * from a second, independent table.
     *
     * So a contact is coloured by how alert IT is, not by one global colour:
     * g_colors[2] is not the contact colour at all. (The DC's own default for
     * that colour is 0xc0a0e8a0, and the ROM uses it in a different branch.) */
    static const uint32_t BLIP_RGB[4] = {
        0xffffffu,   /* 0 unaware    white  */
        0xffff00u,   /* 1 suspicious yellow */
        0xffff00u,   /* 2 searching  yellow */
        0xff0000u    /* 3 combat     red    */
    };
    /* WHAT COUNTS AS A CONTACT. Until 2026-08-20 this loop walked every
     * non-static object in the world and plotted whatever fell inside the
     * radius. That was always an approximation and is now a narrowable one:
     * the DC plots exactly the contents of the blip pool that API[417]/[413]/
     * [422] fill (see hud_radar.h), and nothing else. A guard tower and a
     * parked car are not contacts on the DC no matter how close they are.
     *
     * The pool is used whenever a script has put anything in it. The old
     * sweep survives ONLY as the empty-pool fallback, because not every level
     * script reaches its API[417] calls on this port and a radar that goes
     * blank reads as a regression rather than as the correction it is. That
     * fallback is a deliberate approximation with a stated removal condition:
     * delete it once the corpus is confirmed to fill the pool everywhere the
     * DC does. hud_radar_blip_count() is what to check. */
    /* MEASURED, and it changes the condition: every API[417] call reached at
     * runtime in S27_HQ_3 and S22_GS pushes object 0, so the object-following
     * half of the pool delivers nothing on this port yet (asb_api.c's api_417
     * has the detail). Switching to the pool wholesale would therefore replace
     * a too-generous contact list with an almost-empty one.
     *
     * So the pool REPLACES the sweep only once an object blip has actually
     * arrived; point blips from API[422] are drawn either way, on top of
     * whichever source is active. The removal condition is explicit:
     * when API[417]'s argument is wired, g_blip_object_seen goes true by
     * itself and the sweep stops being used, with no further edit here. */
    /* (1159) The floor plan, FUN_8c0b2758 0x8c0b2aba..0x8c0b2cc0, drawn
     * before the contacts: every sub-object of the active map object
     * (_DAT_8c245f68) through FUN_8c0c5d5a, shifted by the player's position
     * and scaled by the radar scale G_8c25ba94, turned with the view; its
     * vertices tipped once from XZ into the screen plane (G_8c244410).
     * Alpha per sub-object, FUN_8c0b253c: revealed -> ALPA 160 x vertex
     * alpha 200 (0.49); the reveal fades in over 15 ticks (not built);
     * unrevealed -> 0 (the "whole map known" branch, 80 x 100, is not
     * built).  Same rotation as the contacts below, clipped to the rect.
     * HH_RADAR_MAP=0 = without it. */
    {
        static int on = -1;
        if (on < 0) { const char *e = getenv("HH_RADAR_MAP"); on = !(e && e[0] == '0'); }
        const AOBModel *mm = on ? map_hud_active_model() : NULL;
        if (mm && mm->vertex_count > 0) {
            GLint vp[4]; glGetIntegerv(GL_VIEWPORT, vp);
            glEnable(GL_SCISSOR_TEST);
            glScissor((GLint)rx, (GLint)(vp[3] - (ry + rh)), (GLsizei)rw, (GLsizei)rh);
            glDisable(GL_TEXTURE_2D);
            glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
            for (int si = 0; si < mm->surface_count; si++) {
                /* (1162) FUN_8c0b253c: revealed 160 x 200, whole-plan-only
                 * 80 x 100, else 0.  The 15-tick fade-in on a fresh reveal
                 * (G_8c25b3c4/c8) has no writer anywhere on cd1 -- dead. */
                int st = map_hud_active_region_state(si);
                if (st == 0) continue;
                /* (1176) The corners carry their own colours (SIND triple ->
                 * ARGB table): the furniture in Stern Mansion's plan is darker
                 * strips of the same surface. FUN_8c0b253c only rewrites the
                 * alpha (ALPA x corner alpha), the RGB stays per corner.
                 * HH_RADAR_CORNER_RGB=0 = one surface colour. */
                static int corner_rgb = -1;
                if (corner_rgb < 0) { const char *e = getenv("HH_RADAR_CORNER_RGB"); corner_rgb = !(e && e[0] == '0'); }
                float al = st == 2 ? (160.0f / 255.0f) * (200.0f / 255.0f)
                                   : ( 80.0f / 255.0f) * (100.0f / 255.0f);
                /* (1176) obj+4 (160/80) is only the draw switch FUN_8c0c5d5a
                 * tests at 0x8c0c5dc8, not a second alpha: the alpha is the
                 * ARGB table's byte FUN_8c010514 writes (200/100).
                 * HH_RADAR_ALPHA_OLD=1 = the product. */
                {
                    static int aold = -1;
                    if (aold < 0) { const char *e = getenv("HH_RADAR_ALPHA_OLD"); aold = (e && e[0] == '1'); }
                    if (!aold) al = st == 2 ? 200.0f / 255.0f : 100.0f / 255.0f;
                }
                uint32_t argb = mm->surf_argb[si];
                glColor4f((float)((argb >> 16) & 0xff) / 255.0f, (float)((argb >> 8) & 0xff) / 255.0f,
                          (float)(argb & 0xff) / 255.0f, al);
                int c = mm->surf_idx_start[si], end = c + mm->surf_idx_count[si];
                for (int k = 0; k < mm->surf_strip_count[si]; k++) {
                    int len = mm->surf_strip_lens[si][k];
                    if (len < 3 || c + len > end) break;
                    glBegin(GL_TRIANGLE_STRIP);
                    for (int i = 0; i < len; i++, c++) {
                        int vi = mm->indices[c];
                        if (vi < 0 || vi >= mm->vertex_count) continue;
                        if (corner_rgb) {
                            uint32_t ca = aob_corner_argb(mm, c, vi);
                            if (!ca) ca = argb;
                            glColor4f((float)((ca >> 16) & 0xff) / 255.0f, (float)((ca >> 8) & 0xff) / 255.0f,
                                      (float)(ca & 0xff) / 255.0f, al);
                        }
                        float dx = mm->vertices[vi].x - player->pos[0];
                        float dz = mm->vertices[vi].z - player->pos[2];
                        glVertex2f(cx + (dx * cy_ - dz * sy_) * g_scale * sx,
                                   cy + s_my * (dx * sy_ + dz * cy_) * g_scale * sy);
                    }
                    glEnd();
                }
            }
            glDisable(GL_SCISSOR_TEST);
            glEnable(GL_TEXTURE_2D);
        }
    }

    /* (1701) The DC's window clips the contacts and the sweep to the box:
     * the wedge is 91.5 long in a half width of 64, and the original cuts it
     * at the frame (sewer.webm 1:24).  HH_RADAR_CLIP=0 = alt. */
    static int clip = -1;
    if (clip < 0) { const char *e = getenv("HH_RADAR_CLIP"); clip = !(e && e[0] == '0'); }
    if (clip) {
        GLint vp[4]; glGetIntegerv(GL_VIEWPORT, vp);
        glEnable(GL_SCISSOR_TEST);
        glScissor((GLint)rx, (GLint)(vp[3] - (ry + rh)), (GLsizei)rw, (GLsizei)rh);
    }

    int use_pool = g_blip_object_seen;
    int n_contacts = use_pool ? hud_radar_blip_count() : mgr->count;

    for (int i = 0; i < n_contacts; i++) {
        float wx, wz;

        if (use_pool) {
            const RadarBlip *b = &g_blips[i];
            if (!b->active) continue;
            if (b->handle >= 0) {
                if (b->handle >= mgr->count) continue;
                GameObject *bo = mgr->slots[b->handle];
                if (!bo || bo == player) continue;
                wx = bo->pos[0]; wz = bo->pos[2];
            } else if (b->id != 0 && b->pos[0] == 0.0f && b->pos[1] == 0.0f) {
                continue;             /* id-only blip, nothing resolves it yet */
            } else {
                wx = b->pos[0]; wz = b->pos[1];
            }
        } else {
            GameObject *o = mgr->slots[i];
            if (!o || o == player) continue;
            if (o->flags & OBJ_FLAG_STATIC) continue;   /* scenery is not a contact */
            /* (1172) Only enemies: the DC plots nothing but its blip pool, and
             * the sweep put every animated prop on the radar -- 8 orange dots
             * at Stern Mansion's same-spot shot, where the original shows
             * none. HH_RADAR_SWEEP_ALL=1 = every non-static object again. */
            {
                static int all = -1;
                if (all < 0) { const char *e = getenv("HH_RADAR_SWEEP_ALL"); all = (e && e[0] == '1'); }
                if (!all && asb_enemy_index_for_object(i) < 0) continue;
            }
            wx = o->pos[0]; wz = o->pos[2];
        }

        float dx = wx - player->pos[0];
        float dz = wz - player->pos[2];
        float mx = (dx * cy_ - dz * sy_) * g_scale * sx;
        float mz = s_my * (dx * sy_ + dz * cy_) * g_scale * sy;
        int is_point = use_pool && g_blips[i].handle < 0 && edge_on();   /* (1338) FUN_8c0b1aac */
        static int rom_arrow = -1;                         /* (1701) HH_RADAR_ARROW=0 = dots */
        if (rom_arrow < 0) { const char *e = getenv("HH_RADAR_ARROW"); rom_arrow = !(e && e[0] == '0'); }
        if (!is_point && !(rom_arrow && fabsf(mx) < radius + 6.0f * sx && fabsf(mz) < radius + 6.0f * sy) &&
            mx * mx + mz * mz > radius * radius) continue;   /* out of range; the box clips the rest */

        /* (906) The DC keys the colour on the enemy's own +0x4c8c (alert
         * category 0..3, the directive's `category`). This used to be level 0
         * for every contact because nothing mapped an object back to its
         * enemy; asb_enemy_index_for_object() does now. Non-enemies keep
         * level 0 here and get their (905) colour below. Control arm
         * HH_RADAR_ALERTCOL_OLD=1: every contact white again. */
        static int alert_old = -1;
        if (alert_old < 0) alert_old = getenv("HH_RADAR_ALERTCOL_OLD") ? 1 : 0;
        int slot = use_pool ? g_blips[i].handle : i;
        int ei   = slot >= 0 ? asb_enemy_index_for_object(slot) : -1;
        if (asb_enemy_out_of_level(ei)) continue;                /* (1719) 0x8c0b2e8a: record +0 == 0 */
        uint32_t rgb = BLIP_RGB[(ei >= 0 && !alert_old) ? asb_enemy_alert_category(ei) : 0];
        /* (905) The pool loop (0x8c0b2ddc..0x8c0b30d2) has two branches:
         * a record with an enemy (+0x18) takes the alert table above, every
         * other one the colour at r15+116 -- `0x8c25ba64` (API[420]'s second
         * colour, c1; reset default 0xc0ff9000) for an object blip, the
         * record's own +0x0c for a point blip -- drawn by FUN_8c0b1aac. */
        static int old = -1;   /* Kontrollarm HH_RADAR_POOLCOL_OLD=1: alles weiss */
        if (old < 0) old = getenv("HH_RADAR_POOLCOL_OLD") ? 1 : 0;
        if (use_pool && !old) {
            const RadarBlip *b = &g_blips[i];
            if (b->handle < 0)                                    rgb = b->kind ? (uint32_t)b->kind : 0xffffff00u;
            else if (asb_enemy_index_for_object(b->handle) < 0)   rgb = g_colors[1] ? g_colors[1] : 0xc0ff9000u;
            static unsigned char said[RADAR_BLIP_MAX];
            if (!said[i] && getenv("HH_RADAR_TRACE")) {
                said[i] = 1;
                fprintf(stderr, "[radar] Pool-Blip %d gezeichnet: %s, Gegner %d Kategorie %d, Farbe %06x\n", i,
                        b->handle < 0 ? "Punkt" : "Objekt", ei, ei >= 0 ? asb_enemy_alert_category(ei) : -1,
                        (unsigned)(rgb & 0xffffff));
            }
        }
        col[0] = (float)((rgb >> 16) & 0xff) / 255.0f;
        col[1] = (float)((rgb >>  8) & 0xff) / 255.0f;
        col[2] = (float)( rgb        & 0xff) / 255.0f;
        float pf = s_pulse;
        {   /* (1187) 0x8c0b2e9a..0x8c0b2efc: the counter lives in the record and
             * starts at 0 when the record is made (blip_claim's memset) -- each
             * contact pulses in its own phase. HH_RADAR_PULSE_GLOBAL=1 = one
             * shared phase (1178). */
            static int glob = -1;
            if (glob < 0) { const char *e = getenv("HH_RADAR_PULSE_GLOBAL"); glob = (e && e[0] == '1'); }
            if (use_pool && !glob && g_blips[i].handle >= 0) {
                RadarBlip *wb = &g_blips[i];
                wb->pulse_acc += kmyGetDeltaTime() * video_step_rate();
                while (wb->pulse_acc >= 1.0f) { wb->pulse_acc -= 1.0f; if (++wb->pulse > 20) wb->pulse = 0; }
                float c = (float)wb->pulse;
                pf = c < 10.0f ? c / 10.0f : 1.0f - (c - 10.0f) / 10.0f;
            }
        }
        col[3] = s_rom_alpha ? g_jam * pf * (200.0f / 255.0f) : 1.0f;   /* (1178) 0x8c0b2f74 */

        if (is_point && !point_contact_edge(cx, cy, rx, ry, rw, rh, sx, sy, cx + mx, cy + mz, g_blips[i].flag, col))
            continue;
        if (rom_arrow && ei >= 0 && asb_enemy_is_dead(ei)) continue;   /* 0x8c0b2e8a: record +0 == 0 */
        if (rom_arrow && ei >= 0) {
            /* (1701) FUN_8c0b1eec 0x8c0b214a..0x8c0b222a: an enemy is not the
             * dot but a flat triangle, tip 6 ahead along the way he faces,
             * tail 6 behind and 3 to either side (0x8c0b2214 / 0x8c0b221c).
             * Forward = (-sin yaw, -cos yaw), the hero's convention (1175). */
            float j = mgr->slots[slot]->rot[1], fx = -sinf(j), fz = -cosf(j);
            float ax = fx * cy_ - fz * sy_, ay = s_my * (fx * sy_ + fz * cy_);
            glDisable(GL_TEXTURE_2D);
            glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
            glColor4fv(col);
            glBegin(GL_TRIANGLES);
                glVertex2f(cx + mx + 6.0f * ax * sx,               cy + mz + 6.0f * ay * sy);
                glVertex2f(cx + mx + (-6.0f * ax - 3.0f * ay) * sx, cy + mz + (-6.0f * ay + 3.0f * ax) * sy);
                glVertex2f(cx + mx + (-6.0f * ax + 3.0f * ay) * sx, cy + mz + (-6.0f * ay - 3.0f * ax) * sy);
            glEnd();
            glEnable(GL_TEXTURE_2D);
            continue;
        }
        if (use_pool && draw_contact(g_blips[i].handle < 0 ? g_blips[i].flag : 0, cx + mx, cy + mz, sx, sy, col)) continue;
        if (!draw_mesh(SPR_TARGET, 0, cx + mx, cy + mz, 5.0f * sx, 0.0f, col, 1))
            quad(SPR_TARGET, cx + mx, cy + mz, 5.0f * sx, 5.0f * sy, 0.0f, col);
    }

    /* API[422]'s fixed-point blips. Drawn in their own pass when the sweep is
     * the contact source, since that loop only walks objects; when the pool is
     * the source they were already covered above. Their colour is the ARGB the
     * script passed (0xFFFF7B40, orange, at every measured call site) rather
     * than the alert palette -- a placed marker has no alert level. */
    if (!use_pool) {
        for (int i = 0; i < g_blip_n; i++) {
            const RadarBlip *b = &g_blips[i];
            if (!b->active || b->handle >= 0) continue;
            if (b->pos[0] == 0.0f && b->pos[1] == 0.0f) continue;

            float dx = b->pos[0] - player->pos[0];
            float dz = b->pos[1] - player->pos[2];
            float mx = (dx * cy_ - dz * sy_) * g_scale * sx;
            float mz = s_my * (dx * sy_ + dz * cy_) * g_scale * sy;
            if (!edge_on() && mx * mx + mz * mz > radius * radius) continue;

            uint32_t argb = b->kind ? (uint32_t)b->kind : 0xffffff00u;
            col[0] = (float)((argb >> 16) & 0xff) / 255.0f;
            col[1] = (float)((argb >>  8) & 0xff) / 255.0f;
            col[2] = (float)( argb        & 0xff) / 255.0f;
            col[3] = s_rom_alpha ? g_jam * (200.0f / 255.0f) : 1.0f;   /* (1178) 0x8c0b3242 */
            if (edge_on() && !point_contact_edge(cx, cy, rx, ry, rw, rh, sx, sy, cx + mx, cy + mz, b->flag, col))
                continue;                                  /* (1338) FUN_8c0b1aac */
            if (draw_contact(b->flag, cx + mx, cy + mz, sx, sy, col)) continue;
            if (!draw_mesh(SPR_LOCATION, 0, cx + mx, cy + mz, 5.0f * sx, 0.0f, col, 1))
                quad(SPR_LOCATION, cx + mx, cy + mz, 5.0f * sx, 5.0f * sy, 0.0f, col);
        }
    }

    if (order_new) {
    unpack_color(g_colors[3] ? g_colors[3] : 0xff40ff40u, col);
    if (col[3] <= 0.0f) col[3] = 1.0f;
    /* (1160) Jack's arrow: his own forward, (sin j, -cos j) in the plane the
     * transform above maps to "up" for yaw == j, run through the view
     * rotation; the mesh's +Y rotated by a lands on (-sin a, -cos a). */
    float jack_ang = 0.0f;
    {
        float j = player->rot[1];
        float fx = sinf(j), fz = -cosf(j);
        if (s_rom2d) { fx = -sinf(j); fz = -cosf(j); }  /* (1175) his real forward (S05_LAB walk +x at j = -pi/2) */
        float mx = fx * cy_ - fz * sy_, mz = s_my * (fx * sy_ + fz * cy_);
        if (mx * mx + mz * mz > 1e-6f) jack_ang = atan2f(-mx, -mz);
    }
    if (!draw_mesh(SPR_JACK, 0, cx, cy, 8.0f * sx, jack_ang, col, 0))
        quad(SPR_JACK, cx, cy, 8.0f * sx, 8.0f * sy, jack_ang, col);
    }
    /* (1177) The sweep, FUN_8c0b2758 0x8c0b32c2: after the map, the
     * contacts and Jack (0x8c0b31da), before the frame -- additive OVER
     * the plan, not under it (where the map's alpha ate it).
     * HH_RADAR_ORDER_OLD=1 = sweep under the map, arrow after the frame. */
    if (order_new) {
        unpack_color(g_colors[0] ? g_colors[0] : 0x6030a030u, col);
        /* No alpha setter runs before 0x8c0b32c2, so the wedge keeps its
         * corners' alpha 0xff; its colours are dark (up to 0x1b1e22) and
         * added, which is what makes it a faint glow -- +15..20 on the
         * Stern Mansion wall in the original, +2..10 with the old 0.35. */
        col[3] = 1.0f;
        /* (1446) FUN_8c0c5d5a(CONCAT44(1.0f, rot), ...) at 0x8c0b32c2: the
         * wedge at its own size (apex at the origin, 91.5 long, x -71..0),
         * like JAM (126 wide in a 128 rect) and Jack's arrow (17).  The
         * port stretched its half WIDTH to the radar radius, 1.8x, so the
         * wedge reached far out of the window (Originalvideo 2026-11-30).
         * HH_RADAR_SCAN_SCALE_OLD=1 = that again. */
        static int so = -1;
        if (so < 0) { const char *e = getenv("HH_RADAR_SCAN_SCALE_OLD"); so = (e && e[0] == '1'); }
        float sw = so ? radius : g_model[SPR_SCAN].hw * sx;
        if (!draw_mesh(SPR_SCAN, 0, cx, cy, sw, g_sweep, col, 0))
            quad(SPR_SCAN, cx, cy, radius, radius, g_sweep, col);
    }
    if (clip) glDisable(GL_SCISSOR_TEST);
    /* (1172) The frame, FUN_8c0b2758 0x8c0b32ce..0x8c0b3560: four 2-unit
     * bars along the radar rect's edges (left, right, top, bottom), each
     * through G_8c1899f4 in 0xff000000 -- after the map, the contacts and
     * the sweep, before Jack's arrow. HH_RADAR_FRAME=0 = without it. */
    {
        static int on = -1;
        if (on < 0) { const char *e = getenv("HH_RADAR_FRAME"); on = !(e && e[0] == '0'); }
        if (on) {
            float bw = 2.0f * sx, bh = 2.0f * sy;
            glDisable(GL_TEXTURE_2D);
            glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
            glColor4f(0.0f, 0.0f, 0.0f, 1.0f);
            glBegin(GL_QUADS);
                glVertex2f(rx, ry);                glVertex2f(rx + bw, ry);
                glVertex2f(rx + bw, ry + rh);      glVertex2f(rx, ry + rh);
                glVertex2f(rx + rw - bw, ry);      glVertex2f(rx + rw, ry);
                glVertex2f(rx + rw, ry + rh);      glVertex2f(rx + rw - bw, ry + rh);
                glVertex2f(rx, ry);                glVertex2f(rx + rw, ry);
                glVertex2f(rx + rw, ry + bh);      glVertex2f(rx, ry + bh);
                glVertex2f(rx, ry + rh - bh);      glVertex2f(rx + rw, ry + rh - bh);
                glVertex2f(rx + rw, ry + rh);      glVertex2f(rx, ry + rh);
            glEnd();
            glEnable(GL_TEXTURE_2D);
        }
    }
    edge_flush();                                          /* (1338) the arrow queue */

    if (!order_new) {
    unpack_color(g_colors[3] ? g_colors[3] : 0xff40ff40u, col);
    if (col[3] <= 0.0f) col[3] = 1.0f;
    /* (1160) Jack's arrow: his own forward, (sin j, -cos j) in the plane the
     * transform above maps to "up" for yaw == j, run through the view
     * rotation; the mesh's +Y rotated by a lands on (-sin a, -cos a). */
    float jack_ang = 0.0f;
    {
        float j = player->rot[1];
        float fx = sinf(j), fz = -cosf(j);
        if (s_rom2d) { fx = -sinf(j); fz = -cosf(j); }  /* (1175) his real forward (S05_LAB walk +x at j = -pi/2) */
        float mx = fx * cy_ - fz * sy_, mz = s_my * (fx * sy_ + fz * cy_);
        if (mx * mx + mz * mz > 1e-6f) jack_ang = atan2f(-mx, -mz);
    }
    if (!draw_mesh(SPR_JACK, 0, cx, cy, 8.0f * sx, jack_ang, col, 0))
        quad(SPR_JACK, cx, cy, 8.0f * sx, 8.0f * sy, jack_ang, col);
    }

    /* Jamming. The DC order is fade update (0x8c0b3560), jam sprite
     * (0x8c0b3644), then the text overlay (0x8c0b3692) -- so the text
     * draws over the static, not under it. See g_jam's header for the
     * ground truth; the arithmetic below is that condition verbatim. */
    float dcf = kmyGetDeltaTime() * video_step_rate();   /* elapsed DC frames, see g_sweep */
    if (g_alert == 3 && !g_jam_suppress) g_jam -= 0.01f * dcf;
    else                                 g_jam += 0.01f * dcf;
    if (g_jam < 0.0f) g_jam = 0.0f;
    if (g_jam > 1.0f) g_jam = 1.0f;

    if (g_jam < 1.0f) {
        jam_uv_step(dcf);
        /* alpha = (1.0 - v) * 255 at 0x8c0b3644, and draw_mesh takes RGB
         * from the model but alpha from here -- the same split the DC
         * makes, which only ever writes the alpha byte into the widget. */
        col[0] = col[1] = col[2] = 1.0f;
        col[3] = 1.0f - g_jam;
        /* (1701) FUN_8c0c57ec with scale 1 (fldi1 fr4): 126 wide in the 128
         * box, so half the black frame stays black */
        if (!draw_mesh(SPR_JAM, 0, cx, cy, g_model[SPR_JAM].hw > 0.0f ? g_model[SPR_JAM].hw * (sx < sy ? sx : sy) : radius, 0.0f, col, 0))
            quad(SPR_JAM, cx, cy, radius, radius, 0.0f, col);
    }

    /* The state overlay, driven by the global alert level -- see g_alert.
     * 0 draws nothing; 1/2/3 pick warning_yellow / danger_yellow /
     * danger_red, the model's own object order, which matches the DC's
     * `(value - 1) * 4` index arithmetic exactly. */
    if (g_alert > 0) {
        unpack_color(g_colors[4] ? g_colors[4] : 0xffffffffu, col);
        if (col[3] <= 0.0f) col[3] = 1.0f;
        /* (1701) 0x8c0b36a2..0x8c0b36de: centre x = the box's, centre y =
         * y + h - 15 (the -255 is -240 - 15), model units 1:1 -- INSIDE the
         * box.  The port had it below, at 103 %.  HH_RADAR_TEXT_OLD=1 = alt. */
        static int old = -1;
        if (old < 0) { const char *e = getenv("HH_RADAR_TEXT_OLD"); old = (e && e[0] == '1'); }
        float ty = old ? ry + rh + radius * 0.45f : ry + rh - 15.0f * sy;
        float tw = old || g_model[SPR_TEXT].hw <= 0.0f ? radius * 0.8f : g_model[SPR_TEXT].hw * (sx < sy ? sx : sy);
        int ti = g_alert - 1;
        if (!old && ti < g_model[SPR_TEXT].count && g_model[SPR_TEXT].state[ti].cola) {
            SpriteMesh *st = &g_model[SPR_TEXT].state[ti];
            st->cola->sink = &st->cola_argb;
            asw_cola_eval_sink(st->cola);
            for (int c = 0; c < st->corner_count; c++) st->argb[c] = st->cola_argb;
        }
        if (!draw_mesh(SPR_TEXT, ti, cx, ty, tw, 0.0f, col, 0))
            quad(SPR_TEXT, cx, ty, tw, tw * 0.5f, 0.0f, col);
    }

    /* (1177) STALE, kept for the history: HUD_RADAR_JAM IS drawn now, above,
     * with alpha (1 - g_jam) -- the fade float this note asked for.
     * Original note: HUD_RADAR_JAM is deliberately NOT drawn.
     *
     * Its model is understood -- one 126x126 quad sampling u 0..0.180 of the
     * *radar_scan* sheet (it has no .PVR of its own, which is why the old
     * texture-only path silently drew nothing), tinted 0xFFFF0000.
     *
     * And it is NOT an on/off sprite. Ground truth at 0x8c0b3644: the DC
     * draws it unconditionally, every frame, computing a byte alpha as
     * `(1.0 - *0x8c25bf54) * 255` and storing it into the widget before the
     * draw call. So it is a continuously faded interference overlay whose
     * strength lives in a float this port does not model -- at rest that
     * float is 1.0, giving alpha 0, i.e. invisible.
     *
     * The earlier `g_state != 0` trigger was a guess, and wiring the texture
     * through disproved it on sight: a red noise band covered the whole
     * radar, hiding blips, sweep and player. Retired rather than kept
     * working-but-wrong. Drawing it needs the fade float, not a boolean. */

    glBindTexture(GL_TEXTURE_2D, 0);
    glColor4f(1, 1, 1, 1);
    glDisable(GL_BLEND);
    glDisable(GL_TEXTURE_2D);
    glEnable(GL_DEPTH_TEST);
    glMatrixMode(GL_MODELVIEW);  glPopMatrix();
    glMatrixMode(GL_PROJECTION); glPopMatrix();
    glMatrixMode(GL_MODELVIEW);

    /* The floor label, API[418] (todo.md 631). FUN_8c0b2758's tail:
     *
     *     if (strlen(0x8c25bf5c) < 3)
     *         FUN_8c0e9598(Font_EstileSmall, x + w - 7, y + 5, 0xffffffff, buf);
     *
     * with x/w/y the radar rect from API[421] (0x8c25ba7c/84/80) and
     * FUN_8c0e9598 the RIGHT-aligned drawer (583) -- so the two-letter
     * floor code sits in the box's top-right corner. ui_text_draw_now() is
     * left-aligned; the width is subtracted here, in the same 640x480
     * space it draws in. */
    if (g_floor_label[0] && strlen(g_floor_label) < 3) {
        int tx = (int)(g_x + g_w - 7.0f - ui_text_measure("font_estilesmall", g_floor_label));
        ui_text_draw_now("font_estilesmall", tx, (int)(g_y + 5.0f), 0xffffffffu, g_floor_label);
    }
}

void hud_radar_set_floor_label(const char *label)
{
    /* FUN_8c0b3786: strcpy into the 10-byte buffer 0x8c25bf5c, which the
     * cluster reset FUN_8c0b1434 clears with the rest. */
    snprintf(g_floor_label, sizeof(g_floor_label), "%s", label ? label : "");
}

/* ------------------------------------------------------------------ */
/* Public API                                                          */
/* ------------------------------------------------------------------ */

void hud_radar_init(void)
{
    /* (1161) 0x8c0b15c6: G_8c25bfb4 = the stored option (opt_radar 1 = rotating) */
    g_static = g_config.opt_radar ? 0 : 1;
    int found = 0;
    int heur[SPR_COUNT];
    for (int i = 0; i < SPR_COUNT; i++) {
        if (g_tex[i]) { found++; heur[i] = g_additive[i]; continue; }
        g_tex[i] = load_sprite(SPRITE_NAMES[i], &g_additive[i]);
        heur[i] = g_additive[i];              /* (736) was das Texturformat sagt */
        if (g_tex[i]) found++;
    }
    g_loaded = (found > 0);

    /* FUN_8c0b1434, the DC's radar setup, resets both jamming fields. */
    g_jam = 1.0f;
    g_jam_suppress = 0;

    /* Every sprite's geometry, not just its texture -- four of the six are
     * drawn wrong without it. See load_sprite_model()'s header. */
    int with_model = 0;
    for (int i = 0; i < SPR_COUNT; i++) {
        load_sprite_model(i, SPRITE_NAMES[i]);
        if (g_model[i].count > 0) with_model++;
        /* (736) Die Mischart kommt aus dem MODELL, sobald es da ist --
         * siehe den Kommentar bei g_additive. */
        if (g_model[i].additive >= 0) g_additive[i] = g_model[i].additive;
    }
    {   /* (736) Beide Quellen nebeneinander ausdrucken: das Tag entscheidet,
         * die Zeile zeigt, ob die alte Heuristik dasselbe gesagt haette. */
        fprintf(stderr, "[radar] Mischart je Sprite (Tag | Texturformat):");
        for (int i = 0; i < SPR_COUNT; i++)
            fprintf(stderr, " %s=%s|%s", SPRITE_NAMES[i],
                    g_model[i].additive < 0 ? "-" : (g_model[i].additive ? "add" : "norm"),
                    heur[i] ? "add" : "norm");
        fprintf(stderr, "\n[radar] Abtastung je Sprite:");
        for (int i = 0; i < SPR_COUNT; i++)
            fprintf(stderr, " %s=%s", SPRITE_NAMES[i],
                    g_model[i].filter < 0 ? "-" : (g_model[i].filter ? "bili" : "punkt"));
        fprintf(stderr, "\n");
    }
    /* A sprite's texture is NOT reliably "<sprite>.pvr". Two of the six name
     * a different sheet in their own SURF/TEXT tag, and neither has a .PVR
     * under its own name in ANY of the 94 archives that carry the radar:
     *
     *     HUD_RADAR_JAM  -> radar_scan        (u 0..0.180 of the noise sheet)
     *     RADAR_LOCATION -> radar_target_off
     *
     * Both used to load nothing at all, so both drew nothing. (98) papered
     * over the first with a hardcoded JAM -> SCAN alias; this replaces that
     * with the general rule -- ask the model which texture it wants -- which
     * covers RADAR_LOCATION for free and would have covered the first without
     * anyone having to notice it.
     *
     * RADAR_LOCATION is also misnamed by its widget: "radar_target_off" says
     * it is the INACTIVE state of a contact blip, not a place marker.
     *
     * The selector is now ground-truthed too, and it says the off-blip is
     * DEAD CONTENT -- which is why this port is right not to draw it.
     *
     * The DC keeps a real radar-contact table at 0x8c25ba98, stride 0x28,
     * count at _DAT_8c25bf48, appended by FUN_8c0b12e8:
     *
     *     +0x00 / +0x08   x / z          +0x1c   active flag, set to 1
     *     +0x0c           colour/tag     +0x20   BLIP KIND
     *
     * FUN_8c0b1aac then plots one contact, and picks its sprite with the same
     * 1-based idiom the alert text uses: `*(&_DAT_8c25bf7c + (kind - 1) * 4)`,
     * indexing the widget pointers built by FUN_8c0b2310 --
     * 1 -> radar_target, 2 -> radar_location. (Read from the disassembly at
     * 0x8c0b1d40; Ghidra merges this function's two float args into one
     * `undefined8`, so its parameter numbering cannot be trusted here. The
     * prologue spills r5 to r15+64, which is the slot the selection reads.)
     *
     * Nothing ever passes 2. All five native callers of FUN_8c0b12e8
     * hardcode `mov #1,r6`, and the script path -- API[422], whose FIRST
     * popped int is the kind -- passes 1 at every one of its 44 corpus call
     * sites, each with a literal PUSH_INT immediately before the call, so
     * there are no unaccounted-for sites. Built, wired, never selected: the
     * same shape as the fifth alert channel in the enemy-AI notes.
     *
     * Ids are shared, not owned: hud_radar_shutdown() only zeroes them. */
    for (int i = 0; i < SPR_COUNT; i++) {
        if (g_tex[i] || !g_model[i].texname[0]) continue;
        int add = 0;
        unsigned int t = load_sprite(g_model[i].texname, &add);
        if (t) {
            g_tex[i] = t;
            /* (736) nur wenn das Modell nichts gesagt hat */
            if (g_model[i].additive >= 0) g_additive[i] = g_model[i].additive;
            else                          g_additive[i] = add;
            found++;
            fprintf(stderr, "[radar] %s has no .PVR of its own; its model names '%s'\n",
                    SPRITE_NAMES[i], g_model[i].texname);
        }
    }
    g_loaded = (found > 0);

    fprintf(stderr, "[radar] models: %d/%d", with_model, SPR_COUNT);
    for (int i = 0; i < SPR_COUNT; i++) {
        if (!g_model[i].count) continue;
        fprintf(stderr, "  %s(%d st, %.0fx%.0f%s)", SPRITE_NAMES[i],
                g_model[i].count, g_model[i].hw * 2.0f, g_model[i].hh * 2.0f,
                g_model[i].state[0].textured ? "" : ", untextured");
    }
    fprintf(stderr, "\n");

    if (!g_hooked) {
        kmyAddOverlayHook(hud_radar_draw);
        g_hooked = 1;
    }
    fprintf(stderr, "[radar] init_hud_radar: %d/%d sprites in '%s'\n",
            found, SPR_COUNT, game_ahf_get_name());
}

void hud_radar_shutdown(void)
{
    for (int i = 0; i < SPR_COUNT; i++) g_tex[i] = 0;
    g_loaded = 0;
}

void hud_radar_set_params(float x, float y, float w, float h, float scale)
{
    g_x = x; g_y = y;
    if (w > 0.0f) g_w = w;
    if (h > 0.0f) g_h = h;
    if (scale > 0.0f) g_scale = scale;
}

void hud_radar_set_colors(unsigned int c0, unsigned int c1, unsigned int c2,
                          unsigned int c3, unsigned int c4)
{
    g_colors[0] = c0; g_colors[1] = c1; g_colors[2] = c2;
    g_colors[3] = c3; g_colors[4] = c4;
    if (getenv("HH_RADAR_COLOR_TRACE"))
        fprintf(stderr, "[radar] Farben %08x %08x %08x %08x %08x\n", c0, c1, c2, c3, c4);
}

void hud_radar_set_mode(int mode)   { g_mode  = mode;  }
void hud_radar_set_state(int state) { g_state = state; }

/* The global alert level (0..3) that selects the state overlay. Nothing in
 * this port computes it yet -- the DC derives it from a per-enemy field the
 * port does not model (see g_alert) -- so this exists as the wiring point. */
void hud_radar_set_alert(int level)
{
    if (level < 0) level = 0;
    if (level > 3) level = 3;
    g_alert = level;
}

int hud_radar_get_alert(void) { return alert_max(); }   /* the level as of now; the event waits for the frame */
int  hud_radar_active(void)         { return g_loaded; }

/* ------------------------------------------------------------------ */
void hud_radar_alert_selftest(void)
{
    if (!getenv("HH_ALERT_TEST")) return;

    int saved_alert = g_alert, saved_floor = g_alert_floor, saved_n = g_enemy_alert_n;

    /* `FUN_8c0591ac` bildet `max(boden, hoechster Gegner)`. Vier
     * Messungen, weil ein MAXIMUM nur dann belegt ist, wenn beide Seiten
     * einmal gewinnen -- ein Boden, der immer gewinnt, waere eine
     * Zuweisung, und einer, der nie gewinnt, waere tot. */
    hud_radar_clear_enemy_alerts();
    hud_radar_set_alert_floor(0);
    hud_radar_set_enemy_alert(1, 2);
    int enemy_wins = hud_radar_get_alert();          /* 2 */

    hud_radar_set_alert_floor(3);
    int floor_wins = hud_radar_get_alert();          /* 3 */

    hud_radar_set_alert_floor(1);
    int enemy_again = hud_radar_get_alert();         /* wieder 2 */

    hud_radar_clear_enemy_alerts();
    int floor_survives = hud_radar_get_alert();      /* 1 -- der Boden bleibt */

    fprintf(stderr, "[alert-test] Boden: Gegner 2/Boden 0 -> %d, Boden 3 -> %d, "
                    "Boden 1 -> %d, ohne Gegner -> %d  %s\n",
            enemy_wins, floor_wins, enemy_again, floor_survives,
            (enemy_wins == 2 && floor_wins == 3 && enemy_again == 2 && floor_survives == 1)
                ? "max(boden, gegner) -- beide Seiten gewinnen einmal"
                : "ABWEICHUNG");

    g_enemy_alert_n = saved_n;
    g_alert_floor = saved_floor;
    g_alert = saved_alert;
}

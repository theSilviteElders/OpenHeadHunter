/* Auto-generated ASB API stub table for Headhunter PC port.
 * 619 entries matching DC function pointer table at 0x8C147D58.
 * Known implementations are marked; the rest are stubs. */

#include "asb_vm.h"
#include "lighting.h"
#include "mine_pool.h"
#include "rigid_body.h"
#include "object.h"
#include "aoa_loader.h"
#include "ahf_manager.h"
#include "asw_loader.h"
#include "game.h"
#include "aob_loader.h"
#include "camera.h"
#include "config.h"
#include "paths.h"
#include "kamui2.h"
#include "act_loader.h"
#include "apt_loader.h"
#include "ppf_loader.h"
#include "txt_loader.h"
#include "aad_loader.h"
#include "asb_level.h"
#include "screen_fade.h"
#include "player_hp.h"
#include "agd_loader.h"
#include "cani_loader.h"
#include "ui_text.h"
#include "font2d.h"
#include "locale.h"
#include "positional_audio.h"
#include "hud_radar.h"
#include "level_spawns.h"   /* generated -- tools/gen_level_spawns.py */
#include "game_mode.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <math.h>
#include <ctype.h>
#include <dirent.h>
#include <sys/stat.h>

/* ------------------------------------------------------------------ */
/* Popping a value that will be dereferenced                            */
/* ------------------------------------------------------------------ */

/* Defined in asb_vm.c. Prototyped here rather than in asb_vm.h because that
 * header carries unrelated uncommitted work. */
int32_t asb_current_api_index(void);

/* Every reference a script can construct comes from ADDR_A/ADDR_B, so a valid
 * one points either into the script's own mutable frame_a (heap, data1_size
 * bytes) or somewhere inside raw_data -- which covers frame_b, where the
 * string literals live, and the jump table behind it. `need` is how many
 * bytes the caller is about to touch there.
 *
 * Anything else means the script pushed an *integer* where the handler
 * expected a reference, i.e. its pop order or arity disagrees with the real
 * calling convention. Before this check that was a SIGSEGV the moment the
 * value reached libc: api_088 crashed the whole game on S28_30_HQ_4 with
 * name2 = 0x2, a small int popped into a char* slot. A plain `p ? p : ""`
 * or `if (p)` guard does not help -- the address is not NULL, just invalid.
 *
 * Deliberately NOT applied to asb_pop_ref() itself: object handles are pushed
 * with asb_push_ref() from outside the script buffers (see api_042), and
 * rejecting those would break every legitimate object argument. Only values
 * this port actually dereferences can be range-checked, so only those are. */
static int asb_ref_in_script(const asb_script_t *s, const void *p, size_t need)
{
    const char *c = (const char *)p;
    if (s->frame_a && c >= (const char *)s->frame_a &&
        c + need <= (const char *)s->frame_a + s->data1_size)
        return 1;
    if (s->raw_data && c >= (const char *)s->raw_data &&
        c + need <= (const char *)s->raw_data + s->raw_size)
        return 1;
    return 0;
}

/* Pop a value about to be read as a NUL-terminated string. */
static const char *asb_pop_str(asb_script_t *s)
{
    const char *p = (const char *)asb_pop_ref(s);
    if (!p) return NULL;
    if (asb_ref_in_script(s, p, 1)) return p;

    fprintf(stderr, "[asb] '%s': argument %p is not a string reference "
            "(API[%d]) -- ignoring\n",
            s->name ? s->name : "?", (const void *)p, asb_current_api_index());
    return NULL;
}

/* Pop a script "out parameter": a 4-byte slot the handler is about to write
 * back into. Same hazard as the string case, one step worse -- a bad address
 * here corrupts memory instead of only reading it. Real example, the shape
 * every API[183] call site in S05_LAB.ASB uses:
 *
 *     PUSH_INT 4 ; INT_MUL ; ADDR_A 0x54 ; INT_ADD ; DEREF_INT ; PUSH_INT 0
 *
 * i.e. the destination is whatever 32-bit value sits in a script array slot.
 * On the DC that slot genuinely holds a pointer and the write is correct; on
 * this port a real pointer is 64-bit and does not survive a 32-bit script
 * variable, so the same value is meaningless as an address. Rejecting it is
 * the only safe reading -- see todo.md 2026-07-29 (6). */
static void *asb_pop_out(asb_script_t *s)
{
    void *p = asb_pop_ref(s);
    if (!p) return NULL;
    if (asb_ref_in_script(s, p, 4)) return p;

    fprintf(stderr, "[asb] '%s': out-parameter %p is not inside the script "
            "(API[%d]) -- dropping the write\n",
            s->name ? s->name : "?", p, asb_current_api_index());
    return NULL;
}

/* ------------------------------------------------------------------ */
/* Script-driven scene state                                           */
/* ------------------------------------------------------------------ */

/* Current game state set by API[143] (FUN_8c0238a8 on DC). The DC game
 * maintains a state integer per area-script that drives animation state
 * machines and event routing. Scripts read it back via frame_a[8]
 * (their local copy) or via API[342]/[343] flag tests.
 *
 * VESTIGIAL as of 2026-07-29: its only writers were API[143]/[144], which
 * turned out to be the active-camera-slot selector, not scene-state setters
 * (see api_143). Nothing writes this now. The accessor stays because the one
 * remaining reader is a debug print in game_main.c, a file carrying unrelated
 * uncommitted work. Whether a per-area state integer exists at all under some
 * other API is an open question, not a settled one. */
static int g_asb_game_state = 0;

int asb_get_game_state(void) { return g_asb_game_state; }

/* ------------------------------------------------------------------ */
/* Named-sound registry (API[366] / API[367])                          */
/* ------------------------------------------------------------------ */

/* Both API[366] and API[367] are get-or-create string registries on the
 * DC -- same algorithm, different tables:
 *
 *   API[366] -> FUN_8c02c58e: linear scan of a 0x84-stride name table
 *               (count `DAT_8c14881c`), strcpy + bump on miss.
 *   API[367] -> FUN_8c0d4c06: identical, over a 0x40-stride table
 *               (count `_DAT_8c2c1890`), the `.SEQ` sequence registry.
 *
 * Both return the slot index either way, and that index is exactly what
 * the sound-emitter family (API[368]/[370]/[371]/[372]/[376]/[377])
 * takes as its first argument -- confirmed in the corpus, where every
 * emitter call site is preceded by `ADDR_B <string> ; CALL_API 366|367`.
 *
 * IDs are offset by ASB_SND_ID_BASE so an emitter can tell a real sound
 * id apart from the object-manager index API[366] also hands out on this
 * port (see api_366 for why that path is kept). */
#define ASB_SND_MAX      256
#define ASB_SND_ID_BASE  0x5000

static char g_snd_names[ASB_SND_MAX][64];
static int  g_snd_count = 0;

static int asb_sound_name_register(const char *name)
{
    if (!name || !*name) return -1;
    for (int i = 0; i < g_snd_count; i++)
        if (strcasecmp(g_snd_names[i], name) == 0) return ASB_SND_ID_BASE + i;
    if (g_snd_count >= ASB_SND_MAX) return -1;
    snprintf(g_snd_names[g_snd_count], sizeof(g_snd_names[0]), "%s", name);
    return ASB_SND_ID_BASE + g_snd_count++;
}

static const char *asb_sound_name(int id)
{
    id -= ASB_SND_ID_BASE;
    if (id < 0 || id >= g_snd_count) return NULL;
    return g_snd_names[id];
}

/* Shared body for the six emitter-registration APIs. `world_space` maps
 * the DC's type byte: both radii zero selects the non-positional modes
 * (9/10), anything else the 3D modes (1/2). */
static void asb_emitter_register(asb_script_t *s, int sound_id,
                                 float x, float y, float z,
                                 float gain, float ref_dist, float max_dist,
                                 int loop)
{
    const char *name = asb_sound_name(sound_id);
    if (!name) { asb_push_int(s, -1); return; }

    int world = (ref_dist != 0.0f || max_dist != 0.0f);
    int h = pos_audio_emitter_start(name, x, y, z, ref_dist, max_dist,
                                    gain, loop, world);
    asb_push_int(s, h);
}

/* ------------------------------------------------------------------ */
/* Lazy UI-text / locale bring-up                                      */
/* ------------------------------------------------------------------ */

/* The natural place to initialise the text overlay and load the level's
 * locale table is level setup in src/game_main.c -- which carries
 * long-running uncommitted user changes and must not be modified. Doing it
 * lazily from the first API that needs text has the same effect and keeps
 * the whole feature inside files that are safe to touch.
 *
 * Re-runs whenever the open archive changes, since the locale table is
 * per-level (the DC rebuilds &DAT_8c14b658 from "Locale\<level>.csv" on
 * every level load). Font loading inside ui_text_init() is idempotent. */
static void asb_ensure_ui_text(void)
{
    static char last_archive[128] = "";
    const char *cur = game_ahf_get_name();
    if (!cur) return;

    ui_text_init();
    /* Registering the same hook twice is a no-op (kmyAddOverlayHook), so this
     * is safe to call on every archive change alongside ui_text_init(). */
    screen_fade_init();
    player_hp_init();

    if (strcmp(cur, last_archive) == 0) return;
    snprintf(last_archive, sizeof(last_archive), "%s", cur);

    /* Try the archive's own name first (the per-level convention), then the
     * 3 global tables, which is where most shared UI strings live. */
    char base[128];
    snprintf(base, sizeof(base), "%s", cur);
    char *dot = strrchr(base, '.');
    if (dot) *dot = '\0';
    const char *slash = strrchr(base, '/');
    const char *name  = slash ? slash + 1 : base;

    /* Per-level table first so its keys win, then the shared tables. */
    locale_clear();
    int loaded = 0;
    if (locale_load_from_ahf(name) > 0) loaded = 1;
    if (locale_load_from_ahf("STRING_COLLECTION") > 0) loaded = 1;
    if (locale_load_from_ahf("INVENTORY") > 0) loaded = 1;
    if (!loaded)
        fprintf(stderr, "[asb] no locale table found for archive '%s'\n", cur);
}

/* ------------------------------------------------------------------ */
/* Camera auto-tracking target (API[150] sets, API[151] blends)        */
/* ------------------------------------------------------------------ */

/* Mirrors the DC's DAT_8c14885c/_860/_864 global trio: API[150] stashes a
 * world-space point here, API[151] eases the active camera's look-at target
 * toward it. Kept separate from Camera itself because it is script state,
 * not camera state -- it outlives any particular camera. */
static float g_cam_track_target[3] = { 0.0f, 0.0f, 0.0f };
static int   g_cam_track_valid     = 0;

/* ------------------------------------------------------------------ */
/* Resource / ammo inventory (API[309]-[313], [615])                   */
/* ------------------------------------------------------------------ */

/* The DC keeps resource counts in two tables that every API in this cluster
 * shares (see API[311]/[312]/[313]'s writeups):
 *
 *   - a 5-entry "special resource" table at &DAT_8c15229c, 0x48 stride
 *   - a general 256-entry {id, amount} table at _DAT_8c246340, kept DENSE:
 *     consume_resource deletes an exhausted slot and compacts later entries
 *     down over it, so linear scans stay contiguous
 *
 * This models both as one array plus a set of special IDs, which behaves
 * identically for every operation the scripts actually perform (add, consume,
 * query, cap-check) -- the split only matters for the DC's own memory layout.
 *
 * The 5 special IDs are ground-truthed: read directly out of 1ST_READ.BIN at
 * file offset 0x14229c (vaddr 0x8c15229c - 0x8c010000 base), where each
 * 0x48-byte entry starts with its resource id. They are 0x4F, 0x50, 0x52,
 * 0x51, 0x53 in table order. Previously only 0x52 was known, from a
 * single-pickup clamp mentioned in API[311]'s decompile.
 *
 * CAPS ARE NOT MODELLED. `get_resource_limit` reads a configured per-resource
 * cap out of those same tables, but which of each entry's 0x48 bytes holds it
 * was not established -- the remaining fields decode as floats and packed
 * flags, and nothing pinned one down as the cap. Rather than invent a number,
 * caps stay "unset" (ASB_RES_NO_CAP) and cap-dependent calls report no limit.
 * That is the honest behaviour: it never wrongly blocks a pickup, and every
 * place it matters says so in its own comment. */

#define ASB_RES_MAX     256
#define ASB_RES_NO_CAP  (-1)

static const int ASB_RES_SPECIAL_IDS[5] = { 0x4F, 0x50, 0x52, 0x51, 0x53 };

typedef struct {
    int id;
    int amount;
    int cap;        /* ASB_RES_NO_CAP when unknown -- see above */
} AsbResourceSlot;

static AsbResourceSlot g_res[ASB_RES_MAX];
static int             g_res_count = 0;

static int asb_res_is_special(int id)
{
    for (int i = 0; i < 5; i++) if (ASB_RES_SPECIAL_IDS[i] == id) return 1;
    return 0;
}

static AsbResourceSlot *asb_res_find(int id)
{
    for (int i = 0; i < g_res_count; i++)
        if (g_res[i].id == id) return &g_res[i];
    return NULL;
}

/* Find, or append a fresh slot. NULL only when the table is full. */
static AsbResourceSlot *asb_res_find_or_add(int id)
{
    AsbResourceSlot *r = asb_res_find(id);
    if (r) return r;
    if (g_res_count >= ASB_RES_MAX) return NULL;
    r = &g_res[g_res_count++];
    r->id     = id;
    r->amount = 0;
    r->cap    = ASB_RES_NO_CAP;
    return r;
}

/* Delete a slot and compact, mirroring the DC's own shift-down pass so the
 * table stays dense for linear scans. */
static void asb_res_erase(AsbResourceSlot *r)
{
    int idx = (int)(r - g_res);
    if (idx < 0 || idx >= g_res_count) return;
    for (int i = idx; i + 1 < g_res_count; i++) g_res[i] = g_res[i + 1];
    g_res_count--;
}

int asb_resource_amount(int id)
{
    const AsbResourceSlot *r = asb_res_find(id);
    return r ? r->amount : 0;
}

int asb_resource_count(void) { return g_res_count; }

/* ------------------------------------------------------------------ */
/* Scripted camera-path registry (API[497]/load_camera_animation)      */
/* ------------------------------------------------------------------ */

/* The DC hard-errors past 0x31 loaded camera clips (FUN_8c037828); keeping
 * the same cap means a script that depends on hitting the limit behaves the
 * same way here. */
#define CANI_REGISTRY_MAX 0x31

static CaniPath g_cani_paths[CANI_REGISTRY_MAX];
static char     g_cani_names[CANI_REGISTRY_MAX][64];
static int      g_cani_count = 0;

const CaniPath *asb_get_camera_path(int handle)
{
    if (handle < 0 || handle >= g_cani_count) return NULL;
    return &g_cani_paths[handle];
}

int asb_camera_path_count(void) { return g_cani_count; }

/* ------------------------------------------------------------------ */
/* Player object tracking (set by level_reload_scripts, read by API[14]) */
/* ------------------------------------------------------------------ */
static int g_asb_player_slot = -1;   /* objman slot index of the player (Jack) */

void asb_set_player_slot(int slot) { g_asb_player_slot = slot; }
int  asb_get_player_slot(void)     { return g_asb_player_slot; }

/* Resolve an object handle popped off the script stack (an objman slot
 * index, matching the convention used throughout this file) to a
 * GameObject*, or NULL if out of range / the slot is empty. */
static GameObject *asb_resolve_obj(int handle)
{
    ObjectManager *mgr = objman_get_global();
    if (handle < 0 || handle >= mgr->count) return NULL;
    return mgr->slots[handle];
}

/* ------------------------------------------------------------------ */
/* .ACT resource loader (API[226]) -- ambience-zone BSP-tree grid       */
/* ------------------------------------------------------------------ */

/* Ground truth (FUN_8c02503c): pops 2 script strings, concatenates them
 * (prefix + arg1 + arg2 + suffix, per FUN_8c043124's strcat-based path
 * build), and loads the resulting .ACT file into DAT_8c148cbc -- the
 * "ambience zone" grid consulted every frame by FUN_8c04ec14 (fires script
 * events 9/10/0x17 on zone change; see todo.md's room/zone-system rows).
 * The exact DC prefix/suffix string literals aren't identified, so instead
 * of reconstructing the on-disc path byte-for-byte, this resolves against
 * the extracted assets/ tree by basename -- same spirit as api_088's
 * suffix-match resource lookup. */
static ActTree g_ambience_zone_tree;
static int     g_ambience_zone_loaded = 0;

/* API[221]'s camera-collision layer -- the third of the three .ACT trees a
 * level script always loads (world "_col" -> API[218], decoration "_dec" ->
 * API[220], camera "_cam" -> here).  Kept separate from the world tree for
 * the same reason the DC keeps DAT_8c148ce4 separate from DAT_8c148cb8:
 * they are different meshes answering different questions. */
static ActTree g_camera_collision_tree;
static int     g_camera_collision_loaded = 0;

/* API[220]'s "_dec" layer -- the second of the three.  What it is FOR is still
 * open (see api_220), but loading it is independent of naming it. */
static ActTree g_dec_collision_tree;
static int     g_dec_collision_loaded = 0;

/* substring_ok: 0 requires an exact (case-insensitive) basename match,
 * 1 accepts `want` appearing anywhere in the basename (fallback pass —
 * the DC's exact script-string naming convention isn't confirmed, e.g. a
 * script constant "Station" should still resolve against a real file named
 * "E2_GASSTATION_COL.ACT"). */
static int act_find_in_dir(const char *dir, const char *want, int substring_ok,
                            char *out_path, size_t out_size)
{
    DIR *d = opendir(dir);
    if (!d) return 0;
    struct dirent *ent;
    int found = 0;
    while (!found && (ent = readdir(d)) != NULL) {
        if (ent->d_name[0] == '.') continue;
        char child[1024];
        snprintf(child, sizeof(child), "%s/%s", dir, ent->d_name);

        struct stat st;
        if (stat(child, &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) {
            found = act_find_in_dir(child, want, substring_ok, out_path, out_size);
            continue;
        }
        size_t nlen = strlen(ent->d_name);
        if (nlen < 5 || strcasecmp(ent->d_name + nlen - 4, ".act") != 0) continue;
        char base[256];
        size_t blen = nlen - 4;
        if (blen >= sizeof(base)) blen = sizeof(base) - 1;
        memcpy(base, ent->d_name, blen);
        base[blen] = '\0';
        int match = substring_ok ? (strcasestr(base, want) != NULL)
                                  : (strcasecmp(base, want) == 0);
        if (match) {
            strncpy(out_path, child, out_size - 1);
            out_path[out_size - 1] = '\0';
            found = 1;
        }
    }
    closedir(d);
    return found;
}

/* Resolves the current AHF's base name ("AHFDATA_ANGELA_F1.AHF" -> "ANGELA_F1")
 * to its extracted assets/<name>/ directory (same convention as unpack_ahf.py's
 * output layout -- confirmed 1:1 in this session against the real corpus).
 *
 * `preferred_subfolder` (e.g. "COLLISIONS", "TRIGGERS", or NULL): a live
 * debug dump of the raw popped strings (since removed) confirmed the args
 * genuinely are short, deliberate resource identifiers baked into the
 * script's compiled data -- not truncated/garbled reads, e.g. api_226's
 * "Station" and api_218's "tation\" sit at two entirely separate, correctly
 * NUL-terminated addresses in the same script, 16 bytes apart. Since the
 * DC's real path-building prefix/suffix literals are still unrecovered,
 * these short strings alone are ambiguous against assets/<level>/'s full
 * tree (multiple GASSTATION-named .ACT files exist across COLLISIONS/
 * MAPS/TRIGGERS). Each of the 3 callers (API[218]/[226]/[295]) knows which
 * category of .ACT its own DC handle is ground-truthed to consume (main
 * collision mesh, ambience zone, room-trigger grid respectively), so this
 * searches that specific subfolder first before falling back to the whole
 * level tree -- meaningfully narrows the match without needing the
 * unrecovered literal path pieces. */
/* Current archive name -> its extracted assets/<name>/ directory name.
 * "AHFDATA_ANGELA_F1.AHF" -> "ANGELA_F1". */
static int asb_level_base(char *out, size_t out_size)
{
    const char *ahf_name = game_ahf_get_name();
    if (!ahf_name || !*ahf_name) return 0;
    const char *base = ahf_name;
    if (strncasecmp(base, "AHFDATA_", 8) == 0) base += 8;
    else if (strncasecmp(base, "AHFData_", 8) == 0) base += 8;

    snprintf(out, out_size, "%s", base);
    size_t llen = strlen(out);
    if (llen > 4 && strcasecmp(out + llen - 4, ".AHF") == 0) out[llen - 4] = '\0';
    return out[0] != '\0';
}

/* THE two-string convention, resolved exactly. CORRECTED 2026-07-25.
 *
 * Scripts pass resources as a `(directory, name)` pair -- `'Gasstation\'` +
 * `'E2_Gasstation_col'`, `'Jack\'` + `'JackActionOutfit'`, `'5060hz\'` +
 * `'50hz_option'`. Concatenated under the right category folder that is a
 * real path, verbatim:
 *
 *   assets/<LEVEL>/COLLISIONS/GASSTATION/E2_GASSTATION_COL.ACT
 *   assets/HERO/OBJECT/JACK/JACKACTIONOUTFIT.AOB
 *   assets/5060HZ/OBJECT/5060HZ/50HZ_OPTION.AOB
 *
 * This was not knowable before the VM's file-layout bug was fixed (commit
 * 196aedc): `frame_b` pointed into the middle of the string block, so the
 * first argument arrived as `'tation\'` and the second as `'Station'`. The
 * whole basename-search-with-substring-fallback machinery below exists to
 * cope with those corrupted fragments, and its comment reasons at length
 * about "the DC's real path literals being unrecovered" -- there are no
 * missing literals, the strings were simply being read from the wrong
 * offset. The search is kept as a fallback (some scripts do pass a bare
 * name with no directory part) but it is no longer the primary path, and
 * it was actively harmful: its substring pass matches `E2_GASSTATION.ACT`,
 * `_AI`, `_COL`, `_DEC` and `_CAM` equally well and returned whichever the
 * directory walk happened to reach first.
 *
 * Case is normalised by trying the path as given and then upper-cased,
 * since the extracted tree is upper-case but the scripts are mixed-case. */
static int asb_asset_path(const char *dir, const char *name,
                          const char *category, const char *ext,
                          char *out, size_t out_size)
{
    char level[128];
    if (!asb_level_base(level, sizeof(level))) return 0;
    if ((!dir || !*dir) && (!name || !*name)) return 0;

    char rel[512];
    snprintf(rel, sizeof(rel), "%s%s", dir ? dir : "", name ? name : "");
    for (char *p = rel; *p; p++) if (*p == '\\') *p = '/';
    size_t rlen = strlen(rel);
    while (rlen > 0 && rel[rlen - 1] == '/') rel[--rlen] = '\0';
    if (!rel[0]) return 0;

    /* The extracted tree is upper-case throughout; the scripts are mixed
     * case, and so is the archive name the level directory is derived from
     * ("AHFDATA_Hero.AHF" -> "Hero", the directory is "HERO"). Try both
     * spellings of both halves. */
    char upper_level[128];
    snprintf(upper_level, sizeof(upper_level), "%s", level);
    for (char *p = upper_level; *p; p++) *p = (char)toupper((unsigned char)*p);

    char upper_rel[512];
    snprintf(upper_rel, sizeof(upper_rel), "%s", rel);
    for (char *p = upper_rel; *p; p++) *p = (char)toupper((unsigned char)*p);

    /* Roots come from paths.c now (config key `asset_roots`); the count is no
     * longer a literal 2, so relocating the data set does not need an edit
     * here. */
    const int   nroots   = paths_asset_root_count();
    const char *levels[] = { level, upper_level };
    const char *rels[]   = { rel, upper_rel };

    for (int l = 0; l < 2; l++) {
        for (int r = 0; r < 2; r++) {
            for (int i = 0; i < nroots; i++) {
                struct stat st;
                snprintf(out, out_size, "%s/%s/%s/%s.%s",
                         paths_asset_root(i), levels[l], category, rels[r], ext);
                if (stat(out, &st) == 0 && S_ISREG(st.st_mode)) return 1;
            }
        }
    }

    /* Not every resource lives in the level's own archive. Jack's models
     * are in HERO, menu art in HEADHUNTER, and so on -- the DC has all of
     * them resident, this port only ever has one archive open. So fall
     * back to the same relative path under every other extracted archive.
     * The relative part (`JACK/JACKACTIONOUTFIT`) is specific enough that
     * a cross-archive hit is the right file, not a coincidence. */
    for (int i = 0; i < nroots; i++) {
        const char *root = paths_asset_root(i);
        DIR *d = opendir(root);
        if (!d) continue;
        struct dirent *ent;
        while ((ent = readdir(d)) != NULL) {
            if (ent->d_name[0] == '.') continue;
            for (int r = 0; r < 2; r++) {
                struct stat st;
                snprintf(out, out_size, "%s/%s/%s/%s.%s",
                         root, ent->d_name, category, rels[r], ext);
                if (stat(out, &st) == 0 && S_ISREG(st.st_mode)) { closedir(d); return 1; }
            }
        }
        closedir(d);
    }

    out[0] = '\0';
    return 0;
}

/* ------------------------------------------------------------------ */
/* Named-resource handles (API[49] / API[50])                          */
/* ------------------------------------------------------------------ */

/* API[49] resolves a (directory, name) pair to a resource and returns a
 * handle the script stores and passes on; API[50] loads such a pair into a
 * numbered role slot. Both were dead before 2026-07-25 for the same
 * reason: the strings they were handed were corrupted (see
 * asb_asset_path()), so there was nothing to resolve. API[49] pushed a
 * constant 0 and API[50] did nothing at all.
 *
 * The handle is an index into this table plus 1, so 0 keeps its old
 * meaning of "not resolved" for any caller that tests it. */
#define ASB_NAMED_RES_MAX 128

typedef struct {
    char path[512];   /* resolved on-disk path                        */
    char name[128];   /* the script's own name argument, for logging  */
    char ahf[256];    /* the same asset as an ARCHIVE path, or empty  */
    int  slot;        /* API[50]'s role argument, -1 for API[49]      */
} AsbNamedRes;

static AsbNamedRes g_named_res[ASB_NAMED_RES_MAX];
static int         g_named_res_count = 0;


/* The on-disk path this cache stores is a filesystem path
 * (assets/<ARCHIVE>/OBJECT/<dir>/<name>.AOB) but every loader in this port
 * reads through the mounted archive instead (aob_load -> game_ahf_find_entry),
 * so a model can only be spawned from an archive-relative path. Rebuild that
 * from the (dir, name) pair the script gave, exactly the way agd_loader.c's
 * dyno_resolve_model() does for DYNO records, and keep it only if the entry
 * really exists. Empty means "no model behind this handle". */
static void asb_named_res_ahf_build(const char *dir, const char *name,
                                    char *out, size_t out_size)
{
    out[0] = '\0';
    if (!dir || !name || !name[0]) return;

    char rel[200];
    size_t dlen = strlen(dir);
    /* Scripts write the directory with its trailing separator ("Jack\"). */
    while (dlen && (dir[dlen - 1] == '\\' || dir[dlen - 1] == '/')) dlen--;
    if (dlen >= sizeof(rel)) return;
    if (dlen) snprintf(rel, sizeof(rel), "%.*s\\%s", (int)dlen, dir, name);
    else      snprintf(rel, sizeof(rel), "%s", name);

    snprintf(out, out_size, "OBJECT\\%s.AOB", rel);
    for (char *p = out; *p; p++) if (*p == '/') *p = '\\';
    if (game_ahf_find_entry(out)) return;
    out[0] = '\0';
}

static int asb_named_res_register(const char *path, const char *dir,
                                  const char *name, int slot)
{
    /* Lifetime: this table is flushed by asb_named_res_reset(), which
     * asb_manager_clear() calls -- i.e. once per level script (re)load. It
     * must NOT be keyed on the mounted archive: the port temporarily mounts
     * HERO and ENEMIES *inside* a single level's setup and switches back, so
     * an archive-keyed flush would invalidate handles the level's own scripts
     * are still holding (a handle is an index into this table plus 1). That
     * was tried and rejected -- see todo.md (239). */

    /* strcasecmp rather than strcmp: no name comparison in this engine's data
     * path distinguishes case (todo.md (186), FUN_8c0dd3a4). It changes
     * nothing today and is not a bug fix -- `path` comes back from
     * asb_asset_path(), which stats the extracted tree and only ever succeeds
     * on the fully upper-case spelling (all 43832 asset entries are upper
     * case), so both "fx\Foo" and "FX\Foo" already arrive here identical.
     * Kept as defence in depth against a differently-cased extraction; see
     * todo.md (239) for the retraction of the "real bug" claim in (238). */
    for (int i = 0; i < g_named_res_count; i++)
        if (strcasecmp(g_named_res[i].path, path) == 0) {
            if (slot >= 0) g_named_res[i].slot = slot;
            return i + 1;
        }
    if (g_named_res_count >= ASB_NAMED_RES_MAX) return 0;
    AsbNamedRes *r = &g_named_res[g_named_res_count];
    snprintf(r->path, sizeof(r->path), "%s", path);
    snprintf(r->name, sizeof(r->name), "%s", name ? name : "");
    asb_named_res_ahf_build(dir, name, r->ahf, sizeof(r->ahf));
    r->slot = slot;
    if (g_named_res_count < 12)
        fprintf(stderr, "[asb] named_res[%d] role=%d <- %s\n",
                g_named_res_count, slot, path);
    return ++g_named_res_count;
}

const char *asb_named_res_path(int handle)
{
    if (handle <= 0 || handle > g_named_res_count) return NULL;
    return g_named_res[handle - 1].path;
}

/* Archive path for a handle, or NULL when the handle names something that is
 * not a loadable model (a texture, an .ACT, an unresolved pair). */
static const char *asb_named_res_ahf(int handle)
{
    if (handle <= 0 || handle > g_named_res_count) return NULL;
    const char *p = g_named_res[handle - 1].ahf;
    return p[0] ? p : NULL;
}

void asb_named_res_reset(void)
{
    memset(g_named_res, 0, sizeof(g_named_res));
    g_named_res_count = 0;
}

/* The categories a (directory, name) pair can name, most specific first.
 * A script never says which one it means -- the DC knows from the handle
 * type it is building -- so resolution tries each in turn. OBJECT first
 * because every observed API[49]/[50] call site names a model. */
/* Does a loaded script's stored AHF path name the script a script asked for?
   Scripts pass a bare name ("MainMenu"); asb_manager_load() stores the full
   archive path ("HEADHUNTER\SCRIPT\MAINMENU.ASB"). Compare basenames, ignoring
   case and an optional .ASB extension. Used by API[160]/load_script. */
static int asb_script_name_is(const char *path, const char *name)
{
    if (!path || !name || !name[0]) return 0;
    const char *base = path;
    for (const char *p = path; *p; p++)
        if (*p == '\\' || *p == '/') base = p + 1;
    size_t n = strlen(name);
    if (strncasecmp(base, name, n) != 0) return 0;
    const char *rest = base + n;
    return rest[0] == '\0' || strcasecmp(rest, ".ASB") == 0;
}

static int asb_resolve_named(const char *dir, const char *name,
                             char *out, size_t out_size)
{
    static const struct { const char *category, *ext; } CATS[] = {
        { "OBJECT",       "AOB" },
        { "OBJECT",       "AOA" },
        { "TEXTURE",      "PVR" },
        { "COLLISIONS",   "ACT" },
        { "TRIGGERS",     "ACT" },
        { "MAPS",         "ACT" },
        { "ACTIONPOINTS", "APT" },
    };
    for (unsigned i = 0; i < sizeof(CATS) / sizeof(CATS[0]); i++)
        if (asb_asset_path(dir, name, CATS[i].category, CATS[i].ext, out, out_size))
            return 1;
    return 0;
}

static int act_resolve_and_load(const char *arg1, const char *arg2,
                                 const char *preferred_subfolder, ActTree *out)
{
    char level[128];
    if (!asb_level_base(level, sizeof(level))) return 0;

    /* Exact path first -- see asb_asset_path(). */
    if (preferred_subfolder) {
        char exact[512];
        if (asb_asset_path(arg1, arg2, preferred_subfolder, "ACT", exact, sizeof(exact)))
            return act_load_file(out, exact);
    }

    char combined[512];
    snprintf(combined, sizeof(combined), "%s%s", arg1 ? arg1 : "", arg2 ? arg2 : "");
    for (char *p = combined; *p; p++) if (*p == '\\') *p = '/';
    /* Strip trailing separators first -- some call sites pass a
     * directory-style arg with a trailing slash (e.g. "GasStation\"), and
     * naively taking the text after the *last* slash would land on an
     * empty string instead of the real basename ("GasStation"). */
    size_t clen = strlen(combined);
    while (clen > 0 && combined[clen-1] == '/') combined[--clen] = '\0';
    const char *want = combined;
    const char *slash = strrchr(combined, '/');
    if (slash) want = slash + 1;
    if (!*want) return 0;

    const int nroots = paths_asset_root_count();
    char found_path[1024];

    /* Pass 0: preferred subfolder only (exact, then substring). Pass 1:
     * the whole level tree (exact, then substring) -- the original,
     * unbiased fallback behavior. */
    if (preferred_subfolder) {
        for (int pass = 0; pass < 2; pass++) {
            for (int i = 0; i < nroots; i++) {
                char sub_dir[512];
                snprintf(sub_dir, sizeof(sub_dir), "%s/%s/%s",
                         paths_asset_root(i), level, preferred_subfolder);
                if (act_find_in_dir(sub_dir, want, pass, found_path, sizeof(found_path)))
                    return act_load_file(out, found_path);
            }
        }
    }
    for (int pass = 0; pass < 2; pass++) {           /* 0 = exact, 1 = substring fallback */
        for (int i = 0; i < nroots; i++) {
            char level_dir[512];
            snprintf(level_dir, sizeof(level_dir), "%s/%s",
                     paths_asset_root(i), level);
            if (act_find_in_dir(level_dir, want, pass, found_path, sizeof(found_path)))
                return act_load_file(out, found_path);
        }
    }
    return 0;
}

/* Resolves the 2 popped script strings to a real .APT file under
 * assets/<level>/ACTIONPOINTS/ -- same basename-matching convention as
 * act_resolve_and_load (see its comment for why: the DC's exact
 * prefix/suffix path literals aren't recoverable, so this matches by
 * basename, exact first then substring). Kept as a small dedicated
 * function rather than generalizing act_resolve_and_load, since .apt
 * is a different file format/extension with only one relevant subfolder
 * (unlike .act's COLLISIONS/MAPS/TRIGGERS spread). */
static int apt_find_in_dir(const char *dir, const char *want, int substring_ok,
                            char *out_path, size_t out_size)
{
    DIR *d = opendir(dir);
    if (!d) return 0;
    struct dirent *ent;
    int found = 0;
    while (!found && (ent = readdir(d)) != NULL) {
        if (ent->d_name[0] == '.') continue;
        char child[1024];
        snprintf(child, sizeof(child), "%s/%s", dir, ent->d_name);

        struct stat st;
        if (stat(child, &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) {
            found = apt_find_in_dir(child, want, substring_ok, out_path, out_size);
            continue;
        }
        size_t nlen = strlen(ent->d_name);
        if (nlen < 5 || strcasecmp(ent->d_name + nlen - 4, ".apt") != 0) continue;
        char base[256];
        size_t blen = nlen - 4;
        if (blen >= sizeof(base)) blen = sizeof(base) - 1;
        memcpy(base, ent->d_name, blen);
        base[blen] = '\0';
        int match = substring_ok ? (strcasestr(base, want) != NULL)
                                  : (strcasecmp(base, want) == 0);
        if (match) {
            strncpy(out_path, child, out_size - 1);
            out_path[out_size - 1] = '\0';
            found = 1;
        }
    }
    closedir(d);
    return found;
}

static int apt_resolve_and_load(const char *arg1, const char *arg2, AptFile *out)
{
    const char *ahf_name = game_ahf_get_name();
    if (!ahf_name || !*ahf_name) return 0;
    const char *base = ahf_name;
    if (strncasecmp(base, "AHFDATA_", 8) == 0) base += 8;
    else if (strncasecmp(base, "AHFData_", 8) == 0) base += 8;

    char level[128];
    strncpy(level, base, sizeof(level) - 1);
    level[sizeof(level) - 1] = '\0';
    size_t llen = strlen(level);
    if (llen > 4 && strcasecmp(level + llen - 4, ".AHF") == 0) level[llen - 4] = '\0';

    char combined[512];
    snprintf(combined, sizeof(combined), "%s%s", arg1 ? arg1 : "", arg2 ? arg2 : "");
    for (char *p = combined; *p; p++) if (*p == '\\') *p = '/';
    size_t clen = strlen(combined);
    while (clen > 0 && combined[clen-1] == '/') combined[--clen] = '\0';
    const char *want = combined;
    const char *slash = strrchr(combined, '/');
    if (slash) want = slash + 1;
    if (!*want) return 0;

    char found_path[1024];
    for (int pass = 0; pass < 2; pass++) {           /* 0 = exact, 1 = substring fallback */
        for (int i = 0; i < paths_asset_root_count(); i++) {
            char sub_dir[512];
            snprintf(sub_dir, sizeof(sub_dir), "%s/%s/ACTIONPOINTS",
                     paths_asset_root(i), level);
            if (apt_find_in_dir(sub_dir, want, pass, found_path, sizeof(found_path)))
                return apt_load_file(out, found_path);
        }
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* Enemy profiles (.PPF) -- backing store for API[172]                 */
/* ------------------------------------------------------------------ */
/*
 * The DC keeps one 0x8644-byte TYPE record per (file, enum) pair in a fixed
 * pool (_DAT_8c235734), populated by FUN_8c06bf28 + the .ppf text parser
 * FUN_8c06c05c. This port keeps the parsed file instead: src/ppf_loader.c
 * reproduces that parser (validated: all 100 shipped profiles consume every
 * token, and every flat tag matches tools/ppf_profile.py's independent Python
 * reference on all 100 files).
 *
 * Same (file, enum) keying as the DC: the same profile name really does appear
 * with different weapon values, so the pool is keyed on both.
 */
#define ASB_MAX_ENEMY_PROFILES 64

typedef struct {
    char       name[64];
    PpfProfile ppf;
    int        ppf_loaded;   /* 0 = the .PPF file was not found; fields stay at defaults */
    int        arg24;        /* -> record+0x24 */
    int        weapon_arg;   /* raw 4th script int -- part of the (name, weapon) key */
    int        weapon;       /* -> record+0x22 (arg 5 resolves to Wp_Gun + the +0x58 flag) */
    int        grenades;     /* -> record+0x58 */
    int        ballistics;   /* -> record+0x23 = weapon - 1 */
} AsbEnemyProfile;

static AsbEnemyProfile g_asb_enemy_profiles[ASB_MAX_ENEMY_PROFILES];
static int             g_asb_enemy_profile_count = 0;

static int ppf_find_in_dir(const char *dir, const char *want,
                           char *out_path, size_t out_size)
{
    DIR *d = opendir(dir);
    if (!d) return 0;
    struct dirent *ent;
    int found = 0;
    while (!found && (ent = readdir(d)) != NULL) {
        if (ent->d_name[0] == '.') continue;
        char child[1024];
        snprintf(child, sizeof(child), "%s/%s", dir, ent->d_name);
        struct stat st;
        if (stat(child, &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) {
            found = ppf_find_in_dir(child, want, out_path, out_size);
            continue;
        }
        size_t nlen = strlen(ent->d_name);
        if (nlen < 5 || strcasecmp(ent->d_name + nlen - 4, ".ppf") != 0) continue;
        char base[256];
        size_t blen = nlen - 4;
        if (blen >= sizeof(base)) blen = sizeof(base) - 1;
        memcpy(base, ent->d_name, blen);
        base[blen] = '\0';
        /* Exact basename only. Unlike .apt/.act there is no substring
         * fallback here: profile names differ by suffix in ways that make
         * substring matching actively wrong (S22_GS_Inside vs S22_GS_Outside1,
         * Adam1 vs Adam2 vs Adam3). */
        if (strcasecmp(base, want) == 0) {
            strncpy(out_path, child, out_size - 1);
            out_path[out_size - 1] = '\0';
            found = 1;
        }
    }
    closedir(d);
    return found;
}

/* Loads assets/<level>/ENEMYPROFILES/<name>.PPF for the current archive.
 * Returns 1 on success. The DC builds this path from its own literals
 * ("HeadHunter\\" + "EnemyProfiles\\" + name + ".ppf", 0x8c1383d0 ff.); the
 * extracted tree flattens the prefix into the per-level directory, so we
 * match on the level dir plus the basename. */
static int ppf_resolve_and_load(const char *name, PpfProfile *out)
{
    if (!name || !*name) return 0;
    const char *ahf_name = game_ahf_get_name();
    if (!ahf_name || !*ahf_name) return 0;
    const char *base = ahf_name;
    if (strncasecmp(base, "AHFDATA_", 8) == 0) base += 8;
    else if (strncasecmp(base, "AHFData_", 8) == 0) base += 8;

    char level[128];
    strncpy(level, base, sizeof(level) - 1);
    level[sizeof(level) - 1] = '\0';
    size_t llen = strlen(level);
    if (llen > 4 && strcasecmp(level + llen - 4, ".AHF") == 0) level[llen - 4] = '\0';

    /* The script may pass a full DC-style path; keep only the basename. */
    char want[256];
    strncpy(want, name, sizeof(want) - 1);
    want[sizeof(want) - 1] = '\0';
    for (char *p = want; *p; p++) if (*p == '\\') *p = '/';
    char *slash = strrchr(want, '/');
    const char *leaf = slash ? slash + 1 : want;
    size_t wl = strlen(leaf);
    if (wl > 4 && strcasecmp(leaf + wl - 4, ".ppf") == 0)
        ((char *)leaf)[wl - 4] = '\0';
    if (!*leaf) return 0;

    char found_path[1024];
    for (int i = 0; i < paths_asset_root_count(); i++) {
        char sub_dir[512];
        snprintf(sub_dir, sizeof(sub_dir), "%s/%s/ENEMYPROFILES",
                 paths_asset_root(i), level);
        if (ppf_find_in_dir(sub_dir, leaf, found_path, sizeof(found_path)))
            return ppf_load_file(out, found_path);
    }
    return 0;
}

/* Public accessors so a future enemy subsystem can read profiles back
 * without reaching into this file's statics. Returns NULL for a bad index
 * or a profile whose .PPF was never found. */
const PpfProfile *asb_enemy_profile_get(int index)
{
    if (index < 0 || index >= g_asb_enemy_profile_count) return NULL;
    if (!g_asb_enemy_profiles[index].ppf_loaded) return NULL;
    return &g_asb_enemy_profiles[index].ppf;
}

int asb_enemy_profile_count(void) { return g_asb_enemy_profile_count; }

void asb_enemy_profiles_reset(void)
{
    for (int i = 0; i < g_asb_enemy_profile_count; i++)
        if (g_asb_enemy_profiles[i].ppf_loaded)
            ppf_free(&g_asb_enemy_profiles[i].ppf);
    memset(g_asb_enemy_profiles, 0, sizeof(g_asb_enemy_profiles));
    g_asb_enemy_profile_count = 0;
}

/* Query hook for the currently loaded ambience-zone tree (API[226]'s
 * result). Returns -1 if no tree is loaded, else act_classify_point()'s
 * leaf value. */
int asb_ambience_zone_classify(const float pos[3])
{
    if (!g_ambience_zone_loaded) return -1;
    return act_classify_point(&g_ambience_zone_tree, pos);
}

/* Per-frame ambience-zone event dispatcher (asb_ambience_zone_dispatch_events)
 * is defined further below, once g_asb_manager exists -- see the "ambience
 * zone -> event 9/10 dispatch" block near asb_room_check_triggers.
 *
 * NAMING, 2026-08-07: "ambience zone" was this port's own guess ("likely
 * reverb/music zones"). It is the level's TRIGGER tree: the files are
 * TRIGGERS/<Level>/<Name>.ACT (73 on disc), the ROM path prefix is
 * "Triggers\", and the developers' debug menu calls the three kinds
 * "Render Triggers" / "Render AI Triggers" / "Render Map Triggers"
 * (0x8c13550c..0x8c135534). API[464]'s tree below is the AI one -- every
 * resolved script argument at its 38 call sites ends in "_AI", matching the
 * 37 TRIGGERS/*_AI.ACT files. The symbols are left as-is to avoid churn.
 *
 * GAP: FUN_8c04ec14 also runs the same classification over EVERY enemy
 * (DAT_8c14b0cc slots of the 0x4d3c-stride array at DAT_8c14b0bc, position
 * at enemy+0x5c, previous zone per slot at _DAT_8c23054c) against this same
 * tree, dispatching event 0x1a (26) every frame an enemy is in a non-zero
 * zone -- with the enemy record as arg1 -- and event 0x1b (27) with the old
 * zone id when it leaves. Neither is dispatched anywhere on this port, so a
 * script reacting to an enemy entering a zone never fires. See
 * docs/formats.md, "The trigger driver FUN_8c04ec14 and its six events". */

/* A 4th .ACT tree handle, DAT_8c148ce8, loaded by API[464] (FUN_8c02894c --
 * an exact structural sibling of API[226]/FUN_8c02503c: same 2-popped-
 * string, same FUN_8c124784 strcat, same FUN_8c043124 loader call). Its
 * per-frame consumer, also inside FUN_8c04ec14, classifies the player
 * against it and (only while a global flag bit not modeled on this port,
 * DAT_8c14b498 & 0x20, is set) dispatches ASB event 0x17 (23) to every
 * script with the classified zone id as arg -- *every* frame the zone is
 * non-zero, no "on change" gating (unlike the ambience-zone's event 9/10).
 * It also, in the real DC, drives an internal "ActionPoint" activation
 * pool (ground-truthed via FUN_8c018c60/FUN_8c018564's error strings,
 * "Invalid ActionPoint index..."/"Too many valid ActionPoints...") -- a
 * spatial culling system that marks which of a capped set of ActionPoint
 * records are "active" based on the player's current zone. That pool has
 * no consumer anywhere in this port (no ActionPoint concept exists here
 * at all yet), so it's deliberately not modeled -- only the real,
 * script-observable contract (event 0x17 dispatch) is ported, same as
 * how asb_room_check_triggers/asb_ambience_zone_dispatch_events only
 * port the event-dispatch side of their respective DC drivers. */
static ActTree g_actionpoint_zone_tree;
static int     g_actionpoint_zone_loaded = 0;

int asb_actionpoint_zone_classify(const float pos[3])
{
    if (!g_actionpoint_zone_loaded) return -1;
    return act_classify_point(&g_actionpoint_zone_tree, pos);
}

/* ------------------------------------------------------------------ */
/* Room-trigger grid array (API[295]) -- DAT_8c148cc0[]                 */
/* ------------------------------------------------------------------ */
/*
 * Found by grepping every decompiled function referencing DAT_8c148cc0
 * (the array API[565]/register_room_trigger_point and the per-frame
 * driver FUN_8c04ec14 both index into) for a *writer*. FUN_8c0266ac is
 * that writer, and its shape is an exact sibling of FUN_8c02503c/API[226]:
 * pops 2 script strings, strcats them into a path buffer via the same
 * FUN_8c124784 helper, and calls the same FUN_8c043124 .ACT loader --
 * except it also pops a leading grid-index int and stores the result into
 * (&DAT_8c148cc0)[index] instead of the single DAT_8c148cbc handle, and
 * passes FUN_8c043124 a flag of 0 instead of 1 (API[226] always passes 1;
 * the flag's exact effect inside FUN_8c0433bc's recursive reader wasn't
 * traced, but since act_load() already parses every real .ACT file byte-
 * identically regardless of source folder -- confirmed against all 335,
 * including TRIGGERS samples -- it isn't needed to reproduce here).
 * DAT_8c148cc0..DAT_8c148cdc is 8 consecutive 4-byte slots (confirmed via
 * FUN_8c094e6c's reset function zeroing exactly those 8 addresses), so
 * the array holds 8 grids, matching FUN_8c06e868's grid_index parameter
 * and FUN_8c04ec14's DAT_8c14d790 selector.
 *
 * Cross-checked the call shape against real script disassembly (tools/
 * inspect_asb.py --all over the whole AHF corpus): every CALL_API 295 site
 * found (S22_GS, ANGELA_F1, LEILA_OFFICE, most LICENCE_* scripts) pushes
 * exactly {ADDR_B x, ADDR_B y, PUSH_INT grid_index} right before the call,
 * matching this signature. In one script (LICENCE_A04.ASB) the first
 * ADDR_B operand (0x174) lines up with a real data-section string at that
 * same offset, 'Leila\LEATMOS2_Loop' -- plausibly the name of a small
 * TRIGGERS-folder .ACT marking the spatial extent of an ambience-loop
 * zone, which fits the room/zone system's overall purpose. In a live run
 * (S22_GS, grid_index=0, the very first instructions of the script) the
 * actual popped pointers were verified (temporary debug print, since
 * removed) to reference genuinely all-zero bytes at runtime -- i.e. an
 * empty-string call, which act_resolve_and_load() correctly treats as
 * "not found" and no-ops on. Not fully reconciled why this particular
 * call site passes empty strings while others plausibly don't; harmless
 * either way since the loader degrades gracefully. */
#define ASB_MAX_TRIGGER_GRIDS 8

static ActTree g_trigger_grids[ASB_MAX_TRIGGER_GRIDS];
static int     g_trigger_grid_loaded[ASB_MAX_TRIGGER_GRIDS];

static void api_295(asb_script_t *s)   /* [295] FUN_8c0266ac  register_room_trigger_grid(grid_index, arg1, arg2) */
{
    int grid_index = asb_pop_int(s);
    const char *arg2 = asb_pop_str(s);
    const char *arg1 = asb_pop_str(s);

    if (grid_index < 0 || grid_index >= ASB_MAX_TRIGGER_GRIDS) {
        fprintf(stderr, "[asb] register_room_trigger_grid: index %d out of range\n", grid_index);
        return;
    }
    if (g_trigger_grid_loaded[grid_index]) {
        act_free(&g_trigger_grids[grid_index]);
        g_trigger_grid_loaded[grid_index] = 0;
    }
    if (act_resolve_and_load(arg1, arg2, "TRIGGERS", &g_trigger_grids[grid_index])) {
        g_trigger_grid_loaded[grid_index] = 1;
        fprintf(stderr, "[asb] register_room_trigger_grid: grid[%d] <- '%s%s' (%d nodes)\n",
                grid_index, arg1 ? arg1 : "", arg2 ? arg2 : "",
                g_trigger_grids[grid_index].node_count);
    } else {
        fprintf(stderr, "[asb] register_room_trigger_grid: grid[%d] '%s%s' not found\n",
                grid_index, arg1 ? arg1 : "", arg2 ? arg2 : "");
    }
}

/* Query hook: classify `pos` against the loaded trigger grid[index].
 * Returns -1 if that grid slot isn't loaded. This is act_classify_point,
 * the same point-in-region query used for the ambience zone above; the
 * room system compares its result across frames to detect "player
 * entered a new leaf" (see API[565]'s stub comment for the open piece:
 * turning individual registered trigger *points* into room activations
 * still needs FUN_8c06e868's ambiguous field layout). */
int asb_trigger_grid_classify(int grid_index, const float pos[3])
{
    if (grid_index < 0 || grid_index >= ASB_MAX_TRIGGER_GRIDS) return -1;
    if (!g_trigger_grid_loaded[grid_index]) return -1;
    return act_classify_point(&g_trigger_grids[grid_index], pos);
}

/* ------------------------------------------------------------------ */
/* Main world-collision .ACT tree (API[218]) -- DAT_8c148cb8            */
/* ------------------------------------------------------------------ */
/*
 * Found the same way as the trigger-grid loader: grepped every decompiled
 * function referencing DAT_8c148cb8 -- the handle already known from
 * docs/formats.md/todo.md to be the "physical collision mesh" consulted
 * by the Sewer_Rat death-pose ground-snap (FUN_8c046e96) and the
 * line-of-sight/stealth check (FUN_8c09d03c/FUN_8c09d14c) -- for a
 * writer. FUN_8c024e30 is a third sibling of FUN_8c02503c/API[226] and
 * FUN_8c0266ac/API[295]: pops 2 script strings, builds a path via the
 * same FUN_8c124784 strcat helper, calls the same FUN_8c043124 .ACT
 * loader (flag 0, same as the trigger grid) -- but stores straight into
 * the single DAT_8c148cb8 handle rather than an array slot. This is the
 * level's real, "solid geometry" collision tree (COLLISIONS-folder
 * .ACT), as opposed to the ambience-zone (API[226]) and room-trigger
 * (API[295]) grids, which are TRIGGERS-folder trees with no real
 * geometry. Cross-checked against real script disassembly: every level
 * script sampled (ANGELA_F1, LEILA_OFFICE, S22_GS, most LICENCE_*) calls
 * this once during level init, right after a call to API[56] (a
 * completely unrelated "static prop" resource loader -- traced its
 * target, FUN_8c0bc854, and it's an Object\<name> file loader with its
 * own separate string args, not a frame_b string injector as initially
 * suspected when API[295]'s call site showed empty strings).
 */
static ActTree g_collision_tree;
static int     g_collision_tree_loaded = 0;

/* Put the player on walkable floor once the world-collision mesh exists.
 *
 * Why this is needed, and why it lives here. This port has no idea where the
 * DC starts Jack: every script in the corpus spawns the player with a literal
 * (0,0,0) and never repositions him, and five separate probes for the real
 * source came up empty (the possession path only *reads* a position, the
 * "last spawn position" globals belong to the bike race, the level is not
 * authored around the origin, actionpoints are almost all driving-test
 * geometry, and no .ASW node is named like a start marker -- see todo.md).
 * So game_main.c's level_spawn_jack() estimates: XZ centroid of every
 * non-Jack object, Y at their minimum. The Y half of that estimate is already
 * repaired for free, because object.c ground-snaps every dynamic AOB object
 * against this same tree each frame. The XZ half is not -- a bounding-box
 * centroid lands wherever it lands, including inside a wall or out over a
 * void, and no amount of ground-snapping rescues an XZ with no floor under it.
 *
 * This runs at the one moment when both facts are known: the tree has just
 * been parsed, and the player slot is already set. It is deliberately
 * conservative -- if the player already has floor beneath him, nothing moves.
 * Only when the downward ray misses entirely does it relocate, to the
 * upward-facing polygon whose centroid is nearest the current XZ, which keeps
 * the estimate's intent (roughly the middle of the level) while guaranteeing
 * the result is standable.
 *
 * Stated plainly: this makes the guess valid, not correct. It is a port-side
 * repair, not a recovery of the original start position. */
#define ASB_FLOOR_NORMAL_MIN 0.7f   /* cos of the max slope still called "floor" */

/* Set once per level by api_014 the first time a script spawns an actor at
 * real world coordinates, and used as the search centre below instead of the
 * geometric estimate.
 *
 * Why this is better than the centroid guess, and why it is still a guess:
 * a corpus scan of all 337 `API[14]`/spawn_object call sites (2026-08-10)
 * found 78 that pass non-zero literal coordinates -- 48 of them resolvable to
 * concrete XYZ, spread over 13 levels, almost all in the first two dozen
 * instructions of a `<LEVEL>_AS.ASB` logic script. Those are the actors the
 * level's own opening beat places, so they sit *where the action starts*.
 * ANGELA_F1_AS.ASB spawns at (25240, 664, 57354) and (25568, 661, 57680),
 * which independently matches that level's median-object position (X~26000,
 * Z~57600) measured earlier from its `.ASW` -- two unrelated sources agreeing.
 *
 * It is still not Jack's recorded start position: no scripted call places the
 * *player*, which six separate probes have now established (see todo.md
 * (151)). This trades a geometric guess for a scripted anchor, nothing more. */
static float g_asb_scripted_anchor[3];
static int   g_asb_scripted_anchor_valid = 0;
/* 0 while the player still sits wherever the estimate/spawn left him, so a
 * scripted anchor is allowed to overrule it exactly once. */
static int   g_asb_player_anchored = 0;

/* ---- The level's real entry transform ---------------------------------
 *
 * src/level_spawns.h is generated by tools/gen_level_spawns.py from the
 * shipped scripts: every `API[234] set_next_level_spawn(slot, x, y, z, yaw)`
 * paired with the `API[229] request_level_change(<name>)` that follows it.
 * The DC applies that staged transform after the destination's AHF has loaded
 * (FUN_8c09568c), so those five numbers ARE the destination's entry point --
 * see todo.md (171).
 *
 * This is what the anchor above was standing in for. The anchor guessed from
 * "the first actor the level places at real coordinates"; this is the
 * recorded value, authored by the level designers, for the player himself. */

static void asb_place_player_on_floor(void);

/* "HEADHUNTER\SCRIPT\S05_LAB.ASB" -> "S05_LAB". The trailing "_AS" of a logic
 * script is dropped so both halves of a level resolve to the same entry. */
static int level_name_from_script(const char *script_name, char *out, size_t n)
{
    if (!script_name || !out || n < 2) return 0;

    const char *base = script_name;
    for (const char *p = script_name; *p; p++)
        if (*p == '\\' || *p == '/') base = p + 1;

    size_t len = strlen(base);
    if (len > 4 && strcasecmp(base + len - 4, ".ASB") == 0) len -= 4;
    if (len == 0 || len >= n) return 0;

    for (size_t i = 0; i < len; i++)
        out[i] = (char)toupper((unsigned char)base[i]);
    out[len] = '\0';

    if (len > 3 && strcmp(out + len - 3, "_AS") == 0) out[len - 3] = '\0';
    return out[0] != '\0';
}

/* Nearest upward-facing polygon to an XZ, by centroid. Shared by the entrance
 * picker and the placement pass below so both mean the same thing by "floor".
 * Returns the squared XZ distance, or -1.0f if the mesh has no walkable
 * polygon at all; fills *out_c (3 floats) with the winner's centroid. */
static float nearest_walkable_centroid(float cx, float cz, float *out_c)
{
    int   best = -1;
    float best_d2 = 0.0f;

    for (int i = 0; i < g_collision_tree.poly_count; i++) {
        const ActPolygon *p = &g_collision_tree.polys[i];
        if (p->normal[1] < ASB_FLOOR_NORMAL_MIN) continue;   /* not walkable */
        if (p->vert_count < 3) continue;

        float c[3] = { 0, 0, 0 };
        int n = 0;
        for (int v = 0; v < p->vert_count; v++) {
            if (p->indices[v] >= g_collision_tree.point_count) continue;
            const float *pt = g_collision_tree.points[p->indices[v]];
            c[0] += pt[0]; c[1] += pt[1]; c[2] += pt[2];
            n++;
        }
        if (n < 3) continue;
        c[0] /= (float)n; c[1] /= (float)n; c[2] /= (float)n;

        float dx = c[0] - cx, dz = c[2] - cz;
        float d2 = dx * dx + dz * dz;
        if (best < 0 || d2 < best_d2) {
            best = i; best_d2 = d2;
            out_c[0] = c[0]; out_c[1] = c[1]; out_c[2] = c[2];
        }
    }
    return best < 0 ? -1.0f : best_d2;
}

/* Choose between a level's entrances.
 *
 * A level has one per neighbouring level, and they are not interchangeable:
 * S37_39_MALL_SHOP has five, SXX_SHIP_MAIN_STAIRS four (one per deck). The
 * level's own collision mesh settles it -- the entrance closest to a walkable
 * polygon wins, and if even the closest is far away, none of them belongs to
 * the room this port has loaded.
 *
 * The cap comes out of a measurement rather than out of taste. All 150 rows
 * were measured against the extracted meshes with an independent Python
 * parser: the median distance to the nearest walkable centroid is 160 units,
 * 101 of 118 measurable rows are within 500, and the next ones up are 1723,
 * 2552, 5255 ... 132978. A Headhunter level is several streamed rooms and
 * this port loads one .ASW per archive, so those far rows are not near
 * misses -- they are entrances into a different room. 1500 sits in the gap.
 *
 * A ray cast was tried first and thrown away: taking the first hit of a
 * downward ray reported "floor at 1615" for an entrance recorded at Y 540
 * (that was the ceiling), and every fix for it added another tunable
 * constant. Centroid distance needs one number and the corpus says where it
 * goes.
 *
 * Returns NULL when the level is not in the table, the mesh has no floor, or
 * every candidate is out of range; the caller then keeps its previous
 * behaviour. */
#define LEVEL_SPAWN_MAX_FLOOR_DIST 1500.0f

static const LevelSpawn *level_spawn_pick(const char *level)
{
    if (!level || !*level || !g_collision_tree_loaded) return NULL;

    const LevelSpawn *best = NULL;
    float best_d = 0.0f, best_floor_y = 0.0f;
    int candidates = 0;

    /* Two passes over the same proximity test, gameplay exits first: an
     * event-3 row is where the developer's "skip to the next chapter" trigger
     * would have dropped them to test the level, which is not necessarily the
     * level's authored entrance. Only three levels have nothing else, so this
     * costs no coverage. Note the marks are rare on purpose -- 26 of the 40
     * dev-skip pairs stage a transform identical to a real exit and were
     * folded into it by the generator, so those are not marked at all. */
    for (int pass = 0; pass < 2; pass++) {
        for (int i = 0; i < HH_LEVEL_SPAWN_COUNT; i++) {
            const LevelSpawn *e = &g_level_spawns[i];
            /* strcasecmp, not strcmp: every name lookup in this engine folds
             * case (FUN_8c0dd3a4), and 76 asset names in the script corpus are
             * spelled more than one way -- see todo.md (186)+(238). Both sides
             * happen to be upper-case today, so this changes no behaviour; it
             * removes a way for the table to silently stop matching. */
            if (strcasecmp(e->level, level) != 0) continue;
            if (e->debug_skip != pass) continue;
            candidates++;

            float c[3];
            float d2 = nearest_walkable_centroid(e->x, e->z, c);
            if (d2 < 0.0f) continue;

            float d = sqrtf(d2);
            if (!best || d < best_d) { best = e; best_d = d; best_floor_y = c[1]; }
        }
        /* Stop before the dev-skip rows only once a gameplay row has actually
         * cleared the distance gate -- a pass-0 winner that is still 5000 units
         * from any floor is no reason to leave a usable pass-1 row unexamined. */
        if (best && best_d <= LEVEL_SPAWN_MAX_FLOOR_DIST) break;
    }

    if (best && best_d <= LEVEL_SPAWN_MAX_FLOOR_DIST) {
        fprintf(stderr, "[asb] level spawn: '%s' -> (%.0f, %.0f, %.0f) yaw %.0f "
                        "(%d candidate(s), floor %.0f units away at Y %.0f, "
                        "cam slot %d, from %s)\n",
                level, best->x, best->y, best->z, best->yaw_deg, candidates,
                best_d, best_floor_y, best->camera_slot, best->source);
        return best;
    }

    if (candidates) {
        /* Worth seeing rather than silently falling back: it says the room
         * loaded here is not the one those entrances lead into. */
        fprintf(stderr, "[asb] level spawn: '%s' has %d entrance(s), nearest floor "
                        "%.0f units away -- not this room, keeping the scripted anchor\n",
                level, candidates, best ? best_d : -1.0f);
    }
    return NULL;
}

/* Install the level's recorded entry transform as the placement anchor, in
 * preference to the "first actor placed at real coordinates" guess. Called
 * once the collision tree is up, which is also what level_spawn_pick() needs
 * to tell the candidates apart. */
static void asb_apply_level_spawn(const asb_script_t *s)
{
    char level[64];
    if (!level_name_from_script(s ? s->name : NULL, level, sizeof(level))) return;

    const LevelSpawn *e = level_spawn_pick(level);
    if (!e) return;

    g_asb_scripted_anchor[0] = e->x;
    g_asb_scripted_anchor[1] = e->y;
    g_asb_scripted_anchor[2] = e->z;
    g_asb_scripted_anchor_valid = 1;
    g_asb_player_anchored = 0;   /* let the placement pass act on it once */

    GameObject *player = asb_resolve_obj(g_asb_player_slot);
    if (player) player->rot[1] = e->yaw_deg * 3.14159265f / 180.0f;
}

static void asb_place_player_on_floor(void)
{
    if (!g_collision_tree_loaded || g_collision_tree.poly_count <= 0) return;
    GameObject *player = asb_resolve_obj(g_asb_player_slot);
    if (!player) return;

    /* Search around the scripted anchor when there is one; otherwise around
       wherever the player currently is (the old behaviour). */
    float cx = g_asb_scripted_anchor_valid ? g_asb_scripted_anchor[0] : player->pos[0];
    float cz = g_asb_scripted_anchor_valid ? g_asb_scripted_anchor[2] : player->pos[2];

    /* Already standing on something? Then leave it alone -- unless a scripted
       anchor has arrived that the player has not been moved to yet, in which
       case the floor he is on is the one the *estimate* found, not the one the
       level's own script points at. The ray starts far above and ends far
       below so it works regardless of the estimate's Y. */
    if (!(g_asb_scripted_anchor_valid && !g_asb_player_anchored)) {
        float a[3] = { player->pos[0], player->pos[1] + 20000.0f, player->pos[2] };
        float b[3] = { player->pos[0], player->pos[1] - 20000.0f, player->pos[2] };
        ActHit hit;
        if (act_query_segment(&g_collision_tree, a, b, &hit)) return;
    }

    float best_c[3] = { 0, 0, 0 };
    float best_d2 = nearest_walkable_centroid(cx, cz, best_c);

    if (best_d2 < 0.0f) {
        fprintf(stderr, "[asb] place_player_on_floor: no upward-facing polygon in the "
                        "collision mesh — leaving the player at the estimated position\n");
        return;
    }

    fprintf(stderr, "[asb] place_player_on_floor: %s (%.0f, %.0f, %.0f) -> "
                    "(%.0f, %.0f, %.0f), %.0f units away\n",
            g_asb_scripted_anchor_valid ? "scripted anchor" : "estimate",
            cx, player->pos[1], cz,
            best_c[0], best_c[1], best_c[2], sqrtf(best_d2));
    if (g_asb_scripted_anchor_valid) g_asb_player_anchored = 1;

    /* Land slightly above the polygon and let the per-frame ground snap in
       object.c settle the exact height -- it already handles slopes and the
       model's own foot offset, which this has no business duplicating. */
    obj_set_pos(player, best_c[0], best_c[1] + 50.0f, best_c[2]);
    player->phys_last_safe_valid = 0;   /* the old "safe" XZ is meaningless now */
}

static void api_218(asb_script_t *s)   /* [218] FUN_8c024e30  load_collision_resource(arg1, arg2) */
{
    const char *arg2 = asb_pop_str(s);
    const char *arg1 = asb_pop_str(s);

    if (g_collision_tree_loaded) {
        act_free(&g_collision_tree);
        g_collision_tree_loaded = 0;
    }
    if (act_resolve_and_load(arg1, arg2, "COLLISIONS", &g_collision_tree)) {
        g_collision_tree_loaded = 1;
        fprintf(stderr, "[asb] load_collision_resource: loaded '%s%s' (%d nodes, %d polys, %d points)\n",
                arg1 ? arg1 : "", arg2 ? arg2 : "",
                g_collision_tree.node_count, g_collision_tree.poly_count, g_collision_tree.point_count);

        /* Self-test: cast a segment straight through polygon 0's own
         * plane, offset +/-1000 units along its normal from one of its
         * own vertices. This is guaranteed-relevant test geometry (not
         * dependent on player/camera position), so it validates
         * act_query_segment's BSP traversal + Moller-Trumbore test
         * against every newly loaded tree, independent of gameplay. */
        if (g_collision_tree.poly_count > 0) {
            const ActPolygon *p0 = &g_collision_tree.polys[0];
            if (p0->vert_count > 0 && p0->indices[0] < g_collision_tree.point_count) {
                const float *v = g_collision_tree.points[p0->indices[0]];
                float a[3] = { v[0] + p0->normal[0]*1000.0f, v[1] + p0->normal[1]*1000.0f, v[2] + p0->normal[2]*1000.0f };
                float b[3] = { v[0] - p0->normal[0]*1000.0f, v[1] - p0->normal[1]*1000.0f, v[2] - p0->normal[2]*1000.0f };
                ActHit hit;
                int ok = act_query_segment(&g_collision_tree, a, b, &hit);
                /* The material comes along on the hit since 2026-08-11 (see
                 * ActMaterial in act_loader.h). Printing it here makes the
                 * self-test cover the new plumbing too, and it is the only
                 * place in this port that reads a surface material at all. */
                const char *matname = ok ? act_material_name(hit.material) : NULL;
                fprintf(stderr, "[asb] load_collision_resource: self-test segment query %s "
                        "(poly=%d t=%.3f material=%u%s%s)\n",
                        ok ? "HIT" : "MISS (unexpected)", ok ? hit.poly_index : -1, ok ? hit.t : 0.0f,
                        ok ? hit.material : 0u,
                        matname ? " = " : "", matname ? matname : "");
            }
        }

        /* One line naming the level's material mix. The same numbers can be
         * produced independently from the raw .ACT file, so a mismatch here
         * would mean the loader disagrees with the format documentation. */
        {
            unsigned counts[64];
            int leaves = act_material_histogram(&g_collision_tree, counts);
            char line[256];
            int off = 0;
            for (unsigned m = 0; m < 64 && off < (int)sizeof(line) - 32; m++) {
                if (!counts[m]) continue;
                const char *nm = act_material_name(m);
                off += snprintf(line + off, sizeof(line) - off, " %u%s%s=%u",
                                m, nm ? ":" : "", nm ? nm : "", counts[m]);
            }
            fprintf(stderr, "[asb] load_collision_resource: %d leaves, materials%s\n",
                    leaves, off ? line : " (none)");
        }

        /* Before the placement pass, so it aims at the recorded entry point
         * rather than at the geometric estimate or the first scripted actor. */
        asb_apply_level_spawn(s);
        asb_place_player_on_floor();
    } else {
        fprintf(stderr, "[asb] load_collision_resource: '%s%s' not found under assets/<level>/\n",
                arg1 ? arg1 : "", arg2 ? arg2 : "");
    }
}

/* Query hook: real ray/segment-vs-tree collision test against the loaded
 * world-collision mesh (act_query_segment -- see act_loader.h). Returns 0
 * if no tree is loaded or nothing is hit. */
int asb_collision_query_segment(const float a[3], const float b[3], ActHit *out)
{
    if (!g_collision_tree_loaded) return 0;
    return act_query_segment(&g_collision_tree, a, b, out);
}

/* Line-of-sight test: is the segment a->b unobstructed by world geometry?
 * Ground-truthed from FUN_8c09d03c/FUN_8c09d14c (found during this
 * session's systematic sweep 5/10, see todo.md) -- the DC's real stealth/
 * detection check: computes distance, early-rejects beyond a threshold,
 * then raycasts via FUN_8c046e96 (the same real recursive .ACT segment
 * query this port already implements as act_query_segment); LOS is clear
 * if the raycast hits nothing, or if the only thing hit is the target
 * itself (a stored-id match, for when target geometry is baked into the
 * collision mesh). This port's world-collision tree only contains static
 * level geometry, never object meshes, so the "hit the target itself"
 * case can't arise here -- a plain "raycast hits nothing" test is
 * equivalent for every case this port can produce, so that's all this
 * implements (no distance-threshold early-out either, since callers can
 * cheaply check distance themselves before calling this if they want
 * one -- keeping this a pure geometry primitive). Returns 1 if no
 * collision tree is loaded (nothing to obstruct the view). */
int asb_line_of_sight(const float a[3], const float b[3])
{
    ActHit hit;
    return !asb_collision_query_segment(a, b, &hit);
}

/* ------------------------------------------------------------------ */
/* 3D-audio listener attach mode (API[381]-[384])                     */
/* ------------------------------------------------------------------ */
/* Confirmed via FUN_8c0d3798 (the sound-emitter table's per-frame
 * consumer, which branches on this exact mode variable to fetch the
 * listener transform): DAT_8c151d94 selects what feeds the 3D-audio
 * listener each frame:
 *   0 = camera (default)             1 = player object (g_asb_player_slot)
 *   2 = fixed XYZ set by the script  3 = an arbitrary object handle
 * Resolves the earlier "script_enable"/ambiguous-mode-dispatcher finding
 * for API[382] and its 3 table-adjacent siblings 381/383/384. */
static int   g_audio_listener_mode = 0;
static float g_audio_listener_fixed[3];
static int   g_audio_listener_obj_handle = -1;

static void asb_obj_forward_up(GameObject *obj, float *fwd, float *up)
{
    if (obj->flags & OBJ_FLAG_USE_WORLD_MATRIX) {
        float *m = obj->world_matrix;
        float fx = m[2], fy = m[6], fz = m[10];
        float flen = sqrtf(fx*fx + fy*fy + fz*fz);
        if (flen > 0.0001f) { fx /= flen; fy /= flen; fz /= flen; }
        fwd[0] = fx; fwd[1] = fy; fwd[2] = fz;

        float ux = m[1], uy = m[5], uz = m[9];
        float ulen = sqrtf(ux*ux + uy*uy + uz*uz);
        if (ulen > 0.0001f) { ux /= ulen; uy /= ulen; uz /= ulen; }
        up[0] = ux; up[1] = uy; up[2] = uz;
    } else {
        fwd[0] = 0.0f; fwd[1] = 0.0f; fwd[2] = 1.0f;
        up[0]  = 0.0f; up[1]  = 1.0f; up[2]  = 0.0f;
    }
}

/* Called by game_main.c each frame before updating the OpenAL listener.
 * Returns 1 and fills pos/fwd/up if a script-driven override is active,
 * 0 if the listener should keep following the camera (mode 0/default). */
int asb_get_audio_listener_override(float *pos, float *fwd, float *up)
{
    GameObject *obj = NULL;
    switch (g_audio_listener_mode) {
    case 1:
        obj = asb_resolve_obj(g_asb_player_slot);
        break;
    case 2:
        pos[0] = g_audio_listener_fixed[0];
        pos[1] = g_audio_listener_fixed[1];
        pos[2] = g_audio_listener_fixed[2];
        fwd[0] = 0.0f; fwd[1] = 0.0f; fwd[2] = 1.0f;
        up[0]  = 0.0f; up[1]  = 1.0f; up[2]  = 0.0f;
        return 1;
    case 3:
        obj = asb_resolve_obj(g_audio_listener_obj_handle);
        break;
    default:
        return 0;
    }
    if (!obj) return 0;
    pos[0] = obj->pos[0]; pos[1] = obj->pos[1]; pos[2] = obj->pos[2];
    asb_obj_forward_up(obj, fwd, up);
    return 1;
}

/* ------------------------------------------------------------------ */
/* Trigger zones (registered by API[480] FUN_8c028afc on DC)          */
/* ------------------------------------------------------------------ */

/* Push order in scripts: ref, min_x, min_y, min_z, max_x, max_y, max_z
 * DC convention: XZ is the ground plane; Y is ignored in 2D zone checks. */
#define ASB_MAX_TRIGGER_ZONES 32

AsbTriggerZone g_asb_trigger_zones[ASB_MAX_TRIGGER_ZONES];
int            g_asb_trigger_zone_count = 0;

/* NPC objects spawned via API[368] during action-script execution.
 * game_main.c checks this to skip PPF-based fallback spawning. */
int g_asb_script_spawns = 0;

/* RETIRED 2026-08-12 (todo.md (178)) — kept only because asb_vm.h still
 * declares it. API[272]/[273] no longer use this table: they are not a
 * separate flag space at all, they are the *same* FUN_8c070f98/FUN_8c07100c
 * pair as the condition-flag banks below, and 32 bits per id was one eighth of
 * the real 256-bit bank, so 162 of 308 set sites and 286 of 551 test sites in
 * the corpus were silently dropped. Storage moved to g_asb_cond_flags. */
uint32_t g_asb_flags[ASB_FLAG_TABLE_SIZE];

/* ---------------------------------------------------------------------------
 * Condition-flag banks — API[272]/[273], API[322]/[323] and API[338]…[343].
 *
 * CORRECTED 2026-08-12 (todo.md (178)): this was described as "a second,
 * entirely separate flag space from g_asb_flags above". It is not separate.
 * FUN_8c02616c/FUN_8c0261a8 — the ROM side of API[272]/[273] — pop three and
 * two values and hand them straight to FUN_8c070f98/FUN_8c07100c, the same
 * primitives documented here. There is one flag space, and API[272]/[273] are
 * its busiest users by a wide margin (308 + 551 corpus sites).
 *
 * Ground truth is the pair FUN_8c07100c (test) / FUN_8c070f98 (set/clear),
 * which address it as
 *
 *     word = (bank + (bit >> 8)) * 8 + ((bit & 0xff) >> 5)
 *     mask = 1 << (bit & 0x1f)
 *
 * i.e. one flat table of 32-byte (256-bit) records, `bank` selecting a record
 * and `bit` a position inside it, with bits 8 and up spilling into the records
 * that follow.
 *
 * The table's exact extent is no longer a guess. FUN_8c070f60 is its reset
 * function and states both sizes as literals:
 *
 *     memset(0x8c235958, 0, 0x1840);   <- the bit banks: 0x1840/0x20 = 194
 *     memset(0x8c237198, 0, 64);       <- the numbered-byte table below
 *
 * so the banks are exactly 0x00..0xc1, and 0x8c237198 (referenced from both
 * primitives' own literal pools) is the array's end. Independent cross-check:
 * a census of every constant `bank` argument across the decompiled ROM tops
 * out at 0xc1, the last record — see tools/flag_bank_census.py.
 *
 * Which banks exist, and who uses them (ROM census + corpus simulation):
 *
 *   0x00/0x10/0x20/0x50  per-level script flags, via FUN_8c094d98/FUN_8c094db6
 *   0x30/0x40            bike/vehicle audio state (FUN_8c07ba18, FUN_8c082e68)
 *   0x60/0x70/0x83/0x85  script-only banks: no ROM site names them, 93+31+1+2
 *                        API[272] sites do (0x60 is the single busiest bank)
 *   0x80/0x82/0x86/0x87  mixed engine + script use
 *   0x84                 Extras/bonus-gallery unlocks, three sub-ranges at
 *                        +0, +0x10, +0x20 (FUN_8c11acb4); licence scripts set it
 *   0xbc                 one single global flag, always bit 0
 *   0xbd                 general-purpose engine flags, bits 1..6 and 9
 *   0xbe/0xbf            room cleared / room armed (see the room block below)
 *   0xc0/0xc1            mission-objective / journal log state (FUN_8c083658)
 *   per-map              FUN_8c08cb60 and siblings take the bank from a table
 *                        at 0x8c245038 indexed by map, so map-region "visited"
 *                        bits live in a bank chosen at runtime
 *
 * Three record indices reach the scripts through the per-level base helpers:
 * 0, 0x10 and 0x50.
 *
 * A script-relative index becomes a bit position through a per-level base:
 * FUN_8c094d98 adds `DAT_8c150e74[current_level]` (banks 0 and 0x10),
 * FUN_8c094db6 adds `DAT_8c150fe4[current_level]` (bank 0x50). Neither base
 * table is dumped, and their only purpose is to give each level a disjoint
 * slice of one save-persisted array. This port has no savegame and clears
 * every bank on level load (asb_flags_reset, called from
 * level_reload_scripts), so a base of 0 is equivalent — noted here so the
 * missing base tables are not later mistaken for a gap.
 *
 * Why this matters more than the usual stub: API[342] alone decides 69 of the
 * 199 script branches the whole corpus makes on a stub return value, and
 * API[343] another 31 (tools/getter_audit.py). Returning a constant 0 is the
 * correct *initial* answer for a flag — the defect was that nothing could ever
 * change it, so no gated progression in any level could advance. */
/* The DC array is 194 records. 256 is kept deliberately: the ROM primitives
 * bounds-check nothing, so a bank above 193 would run off the end there, while
 * this port would reject it -- neither is "correct", and the corpus never goes
 * past 0xbe, so the wider array is the harmless choice. */
#define ASB_COND_RECORDS 256
#define ASB_COND_RECORDS_DC 194        /* 0x1840 / 0x20, from FUN_8c070f60 */
static uint32_t g_asb_cond_flags[ASB_COND_RECORDS][8];

static int asb_cond_flag_get(int bank, int bit)
{
    int rec = bank + (bit >> 8);
    if (rec < 0 || rec >= ASB_COND_RECORDS) return 0;
    return (int)((g_asb_cond_flags[rec][(bit & 0xff) >> 5] >> (bit & 0x1f)) & 1u);
}

static void asb_cond_flag_set(int bank, int bit, int value)
{
    int rec = bank + (bit >> 8);
    if (rec < 0 || rec >= ASB_COND_RECORDS) return;
    uint32_t mask = 1u << (bit & 0x1f);
    if (value) g_asb_cond_flags[rec][(bit & 0xff) >> 5] |=  mask;
    else       g_asb_cond_flags[rec][(bit & 0xff) >> 5] &= ~mask;
}

/* FUN_8c094d98 / FUN_8c094db6 — per-level base + index. Base is 0 here, see
 * above; kept as named functions so a later pass that recovers the base
 * tables has exactly one place to change. */
static int asb_level_flag_bit(int index)     { return index; }
static int asb_level_flag_bit_alt(int index) { return index; }

/* Public wrappers -- see asb_level.h.  g_asb_cond_flags and its two accessors
 * are static so that every ASB-visible flag write stays inside this file; the
 * AGD door/item spawn pass in agd_loader.c is the first non-script writer, and
 * gets these rather than a second copy of the storage. */
int  asb_cond_flag_query(int bank, int bit)            { return asb_cond_flag_get(bank, bit); }
void asb_cond_flag_write(int bank, int bit, int value) { asb_cond_flag_set(bank, bit, value); }

/* ---------------------------------------------------------------------------
 * Named-trigger enable array -- API[423]/[424]/[425].
 *
 * A 100-slot flag array at 0x8c2e31cc with a parallel activation-timestamp
 * array at 0x8c2e335c. Two independent confirmations of the slot count: the
 * gap between the two bases is 0x190 == 100 * 4, and FUN_8c114b08's reset loop
 * spells `for (i = 0; i < 100; i++)` outright. Timestamps come from the global
 * frame counter DAT_8c14a218, which is kmyGetFrameCount() here.
 *
 * FUN_8c114abc (activate) sets the flag, stamps the frame, and then calls
 * FUN_8c114b42 to broadcast; FUN_8c114af4 (deactivate) only clears the flag.
 *
 * The broadcast half is NOT ported and cannot be faked: FUN_8c114b42 walks two
 * global lists (_DAT_8c2d3030 and _DAT_8c270df8) and reaches every entry whose
 * `[entry+0x4c] + 0xec` equals the trigger id -- a per-object link field on a
 * sub-object type this port does not model at all. Picking some other object
 * set to broadcast to would be invention, so the array is exact and the
 * delivery is absent, which is stated rather than papered over.
 *
 * NOTE this is a different mechanism from API[480]'s g_asb_trigger_zones[]:
 * those are labelled AABBs the camera is tested against each frame, these are
 * numbered slots objects subscribe to. An earlier note in api_423 claimed the
 * zone table made this API implementable; that conflated the two, and is
 * corrected there. */
#define ASB_TRIGGER_SLOTS 100
static int      g_asb_trigger_enabled[ASB_TRIGGER_SLOTS];
static uint32_t g_asb_trigger_stamp[ASB_TRIGGER_SLOTS];

static void asb_trigger_set(int id, int on)
{
    if (id < 0 || id >= ASB_TRIGGER_SLOTS) return;
    g_asb_trigger_enabled[id] = on ? 1 : 0;
    if (on) g_asb_trigger_stamp[id] = kmyGetFrameCount();
}

int asb_trigger_is_active(int id)
{
    if (id < 0 || id >= ASB_TRIGGER_SLOTS) return 0;
    return g_asb_trigger_enabled[id];
}

uint32_t asb_trigger_activated_frame(int id)
{
    if (id < 0 || id >= ASB_TRIGGER_SLOTS) return 0;
    return g_asb_trigger_stamp[id];
}

void asb_triggers_reset(void)      /* FUN_8c114b08 */
{
    uint32_t now = kmyGetFrameCount();
    for (int i = 0; i < ASB_TRIGGER_SLOTS; i++) {
        g_asb_trigger_enabled[i] = 0;
        g_asb_trigger_stamp[i]   = now;   /* the DC stamps, it does not zero */
    }
}

/* ---------------------------------------------------------------------------
 * Numbered scalar flags — API[274]/[275] and API[509]/[510].
 *
 * A third and last flag space, and unrelated to both of the above: a plain
 * byte array at a different base (FUN_8c07107e reads `*(char *)(id +
 * 0x8c237198)`, FUN_8c071064 writes it). Four APIs share it — a byte
 * get/set pair and a bit test/set pair — and none of the four did anything,
 * so it was dead end to end just like the banks above.
 *
 * Stored signed because the original reads through `char` and ORs the
 * sign-extended result before truncating it back into the byte; keeping the
 * type reproduces that without special-casing.
 *
 * The table's real length IS recoverable after all (2026-08-12, todo.md
 * (178)): FUN_8c070f60 resets both flag spaces with literal sizes, and for
 * this one it is `memset(0x8c237198, 0, 64)` -- **64 bytes**. The corpus agrees
 * without being asked: every id API[274]/[275] passes is 1, 0xc, 0x1d or 0x1e,
 * and API[509]/[510] have no call sites at all. 4096 is kept for the same
 * reason ASB_COND_RECORDS stays at 256 -- the ROM bounds-checks nothing, so
 * matching 64 exactly would only trade one wrong behaviour for another. An
 * out-of-range id reads 0 and drops the write rather than corrupting a
 * neighbour.
 *
 * Which ids are live (todo.md (179)/(180)):
 *
 *   0x01        a local state of S22_GS_AS (values 1 and 3)
 *   0x04/05/06  ENGINE ONLY, no script touches them: the S52 bomb countdown,
 *               parked across a level load. FUN_8c030c0e splits the live
 *               record's 16-bit timer into id 4 (high byte) and id 5 (low
 *               byte) plus a byte into id 6, then clears the record;
 *               FUN_8c030ca0 reads all three back and re-shows the HUD. Both
 *               run only while bank 0xbc bit 0 is set.
 *   0x0c        the progression/unlock tier FUN_8c093048 reads; NEWGAME sets
 *               it to -1
 *   0x1d        which of the eight city iterations is current. LEILA_OFFICE_AS
 *               routes the player back through an eight-way ladder on it:
 *               0 S14_FA, 1 S21_FA, 2 S26_FA, 3 S31_FA, 4 S36_FA, 5 S47_FA,
 *               6 S83_FA, 7 SXX_FA_NIGHT. The *_FA levels are one city in
 *               eight states, which is why they all share entry coordinates.
 */
#define ASB_NUMBERED_FLAGS 4096
#define ASB_NUMBERED_FLAGS_DC 64       /* from FUN_8c070f60's memset */
static signed char g_asb_numbered_flags[ASB_NUMBERED_FLAGS];

static int asb_numbered_flag_get(int id)
{
    if (id < 0 || id >= ASB_NUMBERED_FLAGS) return 0;
    return g_asb_numbered_flags[id];
}

static void asb_numbered_flag_set(int id, int value)
{
    if (id < 0 || id >= ASB_NUMBERED_FLAGS) return;
    g_asb_numbered_flags[id] = (signed char)value;
}

/* Both bit APIs build their mask this way. On SH4 a negative shift count
 * makes `1 >> ((~n & 0x1f) + 1)`, which is 0 for every reachable n — so a
 * negative bit index selects nothing at all. Reproduced explicitly because
 * the decompiled form reads like it might do something else. */
static uint32_t asb_flag_bit_mask(int bit)
{
    return (bit < 0) ? 0u : (1u << (bit & 0x1f));
}

/* DAT_8c14a160, read by API[228]. Written by FUN_8c04ec14 under exactly the
 * condition that fires the ambience-zone *leave* event — see
 * asb_ambience_zone_dispatch_events near the end of this file. */
static int g_asb_zone_transition = 0;

/* FUN_8c070f60 -- the real reset, and the only thing in the ROM that clears
 * either flag space. It has exactly two callers: FUN_8c04c00c (boot-time engine
 * init) and API[271], whose sole corpus caller is NEWGAME.ASB. So these flags
 * are cleared at boot and on New Game, never on a level change. Both static
 * arrays are already zero at program start, which covers the boot case. */
void asb_flags_reset_all(void)
{
    memset(g_asb_cond_flags, 0, sizeof(g_asb_cond_flags));
    memset(g_asb_numbered_flags, 0, sizeof(g_asb_numbered_flags));
    g_asb_zone_transition = 0;
}

/* Called from game_main.c's level_reload_scripts, i.e. once per level load.
 * CORRECTED 2026-08-12 (todo.md (179)): it used to clear all three flag spaces
 * here, which threw away the entire progression state on every level change --
 * the flags exist precisely to survive one. Numbered flag 0x1d, for one,
 * carries which of the eight city iterations is current, and LEILA_OFFICE_AS
 * routes the player back through an eight-way ladder on it; wiped per level,
 * that ladder always took branch 0 and sent the player to S14_FA forever.
 *
 * What legitimately is per-level is the zone-transition id (DAT_8c14a160, a
 * zone id the ambience dispatcher rewrites every frame anyway). */
void asb_flags_reset(void)
{
    g_asb_zone_transition = 0;
}

/* Reference to the active level script manager — set by game_main.c so that
 * api_162 (inter-script event dispatch) can reach all running scripts. */
static asb_manager_t *g_asb_manager = NULL;
void asb_set_manager(asb_manager_t *m) { g_asb_manager = m; }
asb_manager_t *asb_get_manager(void) { return g_asb_manager; }

/* Reverse lookup: find which slot in g_asb_manager->scripts[] a running
 * script's own asb_script_t* occupies. Needed by API[15]/link_script,
 * whose ground truth (FUN_8c021598) stores the DC's own incoming
 * CALL_API argument (the calling script's pointer — the same value every
 * one-arg CALL_API target receives, confirmed via FUN_8c0dc278's case 7)
 * directly into the target object's linked_scripts[] slot, i.e. it
 * self-links the calling script rather than popping a second operand. */
static int asb_find_script_slot(const asb_script_t *s)
{
    if (!g_asb_manager || !s) return -1;
    for (int i = 0; i < g_asb_manager->count; i++)
        if (g_asb_manager->scripts[i] == s) return i;
    return -1;
}

/* "Current script" slot globals used by fire_event's -1/-3 special targets
 * (DC: DAT_8c151dec / DAT_8c151de4, ground-truthed via FUN_8c023d80). Stored
 * as an index into g_asb_manager->scripts[] — the same convention already
 * used by GameObject.linked_scripts[]/API[164] to stand in for the DC's raw
 * script pointers. -1 = unset.
 *
 * The "-2" slot (DAT_8c151de8) used to be listed here as "setter never
 * identified". FOUND 2026-08-07: FUN_8c0cec74(level_name), called once per
 * level from FUN_8c094e6c, builds "<prefix>script\<level_name>.asb" and scans
 * the global script array (DAT_8c295eac, count DAT_8c151d3c) for the script
 * whose own path string (+8) matches, storing it in DAT_8c151de8. So -2 is
 * the LEVEL'S OWN MAIN SCRIPT -- which is why its readers are engine
 * subsystems rather than scripts: the camera cluster (0x8c030xx-0x8c031xx),
 * FUN_8c0988c0, FUN_8c060018, FUN_8c0af6dc all notify the level script
 * directly. Resolved lazily below by matching the level base name, since
 * this port loads scripts by file rather than by the DC's path string. */
static int g_asb_current_script_neg1 = -1;  /* set by API[163] set_current_script */
static int g_asb_current_script_neg3 = -1;  /* set by API[161] */

/* ------------------------------------------------------------------ */
/* Global entity name→handle registry (DC: shared DAT at fixed addr)  */
/* API[199] writes; API[366] reads. Both scripts share this table.     */
/* ------------------------------------------------------------------ */
#define ASB_ENTITY_REGISTRY_SIZE 128
typedef struct { char name[128]; int handle; } AsbEntityEntry;
static AsbEntityEntry g_entity_registry[ASB_ENTITY_REGISTRY_SIZE];
static int            g_entity_registry_count = 0;

void asb_entity_registry_clear(void) { g_entity_registry_count = 0; }

static void asb_entity_registry_set(const char *name, int handle)
{
    if (!name || !name[0]) return;
    for (int i = 0; i < g_entity_registry_count; i++) {
        if (strcasecmp(g_entity_registry[i].name, name) == 0) {
            g_entity_registry[i].handle = handle;
            return;
        }
    }
    if (g_entity_registry_count >= ASB_ENTITY_REGISTRY_SIZE) return;
    strncpy(g_entity_registry[g_entity_registry_count].name, name, 127);
    g_entity_registry[g_entity_registry_count].handle = handle;
    g_entity_registry_count++;
    fprintf(stderr, "[asb] registry[%d]: '%s' = %d\n",
            g_entity_registry_count - 1, name, handle);
}

static int asb_entity_registry_get(const char *name)
{
    if (!name || !name[0]) return -1;
    for (int i = 0; i < g_entity_registry_count; i++) {
        if (strcasecmp(g_entity_registry[i].name, name) == 0)
            return g_entity_registry[i].handle;
    }
    return -1;
}

/* ------------------------------------------------------------------ */
/* Enemy model registry (populated at level init from ENEMIES.AHF)    */
/* ------------------------------------------------------------------ */
#define ASB_MAX_ENEMY_MODELS 16
static char g_enemy_aob_paths[ASB_MAX_ENEMY_MODELS][256];
static int  g_enemy_aob_count = 0;

void asb_clear_enemy_models(void) { g_enemy_aob_count = 0; }

void asb_register_enemy_model(const char *path)
{
    if (!path || g_enemy_aob_count >= ASB_MAX_ENEMY_MODELS) return;
    strncpy(g_enemy_aob_paths[g_enemy_aob_count], path, 255);
    g_enemy_aob_paths[g_enemy_aob_count][255] = '\0';
    g_enemy_aob_count++;
}

/* ------------------------------------------------------------------ */
/* API stub implementations                                           */
/* ------------------------------------------------------------------ */

/* Scheduled-event queue (ASB event 0x00). Implemented in asb_vm.c and
 * declared here rather than in asb_vm.h, which carries unrelated uncommitted
 * work -- same pattern as asb_current_api_index()/asb_hero_action_tick().
 * Delays are counted in the DC's game-logic ticks; see asb_vm.c. */
#define ASB_TIMER_TICKS_PER_SECOND 30
int  asb_script_schedule_event(asb_script_t *s, uint32_t arg0, uint32_t arg1,
                               int32_t ticks);
void asb_script_cancel_scheduled(asb_script_t *s);

static void api_000(asb_script_t *s)   /* [  0] FUN_8c021dd0  schedule_event(arg0, delay_ticks) */
{
    /* CORRECTED 2026-08-11. This was `queue_timed_script_value (tentative)`,
     * and the reason it was tentative is now gone: the comment said "No
     * consumer of this queue was found in the decompiled corpus this pass
     * (presumably read by a per-script tick this project hasn't traced yet)".
     * That tick is **FUN_8c0cef40**, called once per logic tick from
     * 0x8c04f054 (gated on bit 3 of the DAT_8c14b498 mode flags). It walks
     * every running script in the DAT_8c295eac array, counts every queue
     * entry down, and on reaching zero calls
     *     FUN_8c0dc278(script, 0, entry[0], entry[1])
     * -- i.e. it dispatches **ASB event 0x00** to the owning script with the
     * queued pair as EVENT_ARG(0)/EVENT_ARG(1), then removes the entry by
     * copying the current last one over it (FUN_8c123e20, 0xc bytes).
     *
     * So event 0x00 is a **scheduled-timer expiry**, not a per-frame update
     * tick -- with 197 handlers across 118 corpus scripts it is one of the
     * most-used events in the game, and it was missing entirely from the
     * event catalogue in todo.md (125). It has no `fire_event` sender, which
     * is why every constant-argument sender scan came up empty: the sender is
     * a service, not a script.
     *
     * Shape (FUN_8c021dd0 -> FUN_8c0cee28): pops delay first, arg0 second,
     * so the script pushes `arg0, delay_ticks`. arg1 is hardwired to 0 here;
     * API[2] is the variant that sets both. 151 corpus call sites over 66
     * scripts, delays 1..360 ticks (the single most common call is delay=1,
     * "wake me next tick"). */
    int32_t  ticks = asb_pop_int(s);
    uint32_t arg0  = (uint32_t)asb_pop_int(s);
    asb_script_schedule_event(s, arg0, 0, ticks);
}

static void api_001(asb_script_t *s)   /* [  1] FUN_8c021e04  schedule_event_seconds(arg0, delay_seconds) */
{
    /* CORRECTED 2026-08-11 together with API[0] above -- see there for the
     * consumer (FUN_8c0cef40) and for what event 0x00 actually means.
     *
     * The previous label, `queue_timed_script_value_scaled`, read the
     * `0x32`/`0x3c` pair as "the confirmed cutscene playing threshold-relax
     * flag". It is not: DAT_8c149f5c is the **PAL/NTSC flag** (50 vs 60),
     * already established from three independent uses elsewhere in the ROM.
     * FUN_8c0cee62 computes
     *     ticks = (int)(seconds * (float)(fps >> 1) + 0.5f)
     * with the 0.5f rounding term read straight out of the ROM at
     * 0x8c0ceecc. `fps >> 1` is 30/25 -- the game-logic rate, half the video
     * rate -- so the popped float really is **seconds**, not a multiplier.
     * The corpus agrees: 101 sites, delays 0.1 .. 82.93 s, dominated by
     * round 1.0 and 3.0 with plenty of authored values like 13.2 and 0.7.
     *
     * Shape: pops the float first, arg0 second, so the script pushes
     * `arg0, delay_seconds`. arg1 is hardwired to 0. */
    float    seconds = asb_pop_float(s);
    uint32_t arg0    = (uint32_t)asb_pop_int(s);

    float ticks_f = seconds * (float)ASB_TIMER_TICKS_PER_SECOND + 0.5f;
    asb_script_schedule_event(s, arg0, 0, (int32_t)ticks_f);
}

static void api_002(asb_script_t *s)   /* [  2] FUN_8c021e40  schedule_event2_seconds(arg0, arg1, delay_seconds) */
{
    /* CORRECTED 2026-08-11 -- see API[0] for the consumer and API[1] for the
     * seconds->ticks conversion, both shared with this one.
     *
     * The only difference to API[1] is that FUN_8c0ceed0 stores a caller-
     * supplied arg1 instead of a hardwired 0, so the handler can read both
     * EVENT_ARG(0) and EVENT_ARG(1). Register mapping taken from the
     * instruction stream rather than Ghidra's parameter numbering (which
     * misorders SH-4 mixed int/float arguments): FUN_8c0ceed0's r5 becomes
     * entry[0] and r6 becomes entry[1], and API[2] loads r5 from its *third*
     * pop and r6 from its second -- so the script pushes
     * `arg0, arg1, delay_seconds`, matching the pop order below. */
    float    seconds = asb_pop_float(s);
    uint32_t arg1    = (uint32_t)asb_pop_int(s);
    uint32_t arg0    = (uint32_t)asb_pop_int(s);

    float ticks_f = seconds * (float)ASB_TIMER_TICKS_PER_SECOND + 0.5f;
    asb_script_schedule_event(s, arg0, arg1, (int32_t)ticks_f);
}

static void api_003(asb_script_t *s)   /* [  3] FUN_8c021e84  cancel_scheduled_events() */
{
    /* CORRECTED 2026-08-11. Previously `reset_script_field_0x28 (tentative)`
     * with the honest note "no reader of +0x28 has been traced, so there's
     * nothing to reset". +0x28 is the scheduled-event queue's entry count
     * (API[0]/[1]/[2] append there, FUN_8c0cef40 drains it), so zeroing it is
     * exactly "forget every pending timer of this script". The DC body is
     * three instructions and takes no VM operand -- it acts on the implicit
     * self-script pointer every CALL_API handler receives. */
    asb_script_cancel_scheduled(s);
}

static void api_004(asb_script_t *s)   /* [  4] FUN_8c022038  start_screen_fade_alt (tentative) */
{
    /* DC: pops (duration, packed_argb_color) and forwards to the
     * IDENTICAL FUN_8c070114 API[5]/start_screen_fade below targets --
     * same 2 arguments, but with the hardcoded selector literal `0`
     * instead of `1` (see API[5]'s comment: that function branches
     * internally on this value, picking between 2 different transition
     * constant sets, `_DAT_8c23592c`-family vs. `DAT_8c0701dc`-family).
     * Reads as the sibling fade call for the opposite transition
     * direction/style (fade-in vs. fade-out, exact mapping not
     * individually confirmed). 91 real corpus call sites across 80
     * scripts. Ground-truthed via FUN_8c022038/FUN_8c070114. No
     * IMPLEMENTED 2026-08-19 (todo.md (261)).  "No screen-fade system
     * exists on this port" is retracted -- `src/screen_fade.c` is that
     * system.  Style `0` here against API[5]'s `1`, matching the DC's own
     * two hardcoded literals. */
    int duration = asb_pop_int(s);
    int argb     = asb_pop_int(s);
    screen_fade_start((uint32_t)argb, duration, 0);
}

static void api_005(asb_script_t *s)   /* [  5] FUN_8c022070  start_screen_fade (tentative) */
{
    /* DC: pops (duration, packed_argb_color) and forwards to
     * FUN_8c070114(color, 1, duration) -- the literal `1` is hardcoded
     * by this wrapper, not popped, selecting one of 2 internal
     * interpolation branches. That function extracts an alpha byte
     * from the color's top byte (`color >> 0x18`, defaulting to `0xff`
     * if `0`), computes a frame-count ramp from `duration - 3`, and
     * writes a small transition-state record (`_DAT_8c235928`/`_92c`/
     * `_930`/`_934`/`_938`) plus a pointer to it (`DAT_8c0701d4`) --
     * the shape of a real **screen fade/color-transition effect**
     * (alpha ramp over N frames), though no per-frame consumer of that
     * state was traced this pass to fully confirm it renders a
     * full-screen overlay specifically (vs. some other color-ramped
     * effect). 102 real corpus call sites across 52 scripts, plausible
     * for a fade-to-color primitive used across many level
     * transitions/cutscenes. Ground-truthed via FUN_8c022070/
     * FUN_8c070114. No screen-fade system exists on this port, so pop
     * the 2 values to keep the stack balanced (previous stub already
     * did this correctly -- label-only fix). */
    /* IMPLEMENTED 2026-08-19 (todo.md (261)).  `src/screen_fade.c` draws
     * the overlay through kmyAddOverlayHook, so it lands after the text
     * overlay -- a screen fade covers what is under it, subtitles
     * included.  Style `1` is hardcoded by this wrapper, exactly as the
     * DC hardcodes it; which style is fade-in and which fade-out is NOT
     * established (see screen_fade.h) -- the mapping used here follows
     * the two APIs' own names and can be flipped in one place. */
    int duration = asb_pop_int(s);
    int argb     = asb_pop_int(s);
    screen_fade_start((uint32_t)argb, duration, 1);
}

static void api_006(asb_script_t *s)   /* [  6] FUN_8c02119c  set_cursor_pair_bank (tentative) */
{
    /* DC: pops 2 ints, stores them into a growable-list cursor pair
     * (DAT_8c147c54/DAT_8c147c50 — "set current pointer" per todo.md,
     * paired with API[8]'s "advance by 0x10-byte stride, reset sub-index"
     * below; purpose/consumer not traced). Ground-truthed via
     * FUN_8c02119c. Pop the 2 values to keep the stack balanced (previous
     * stub popped nothing — same bug class as API[397] etc.); nothing to
     * store them into since no consumer of that cursor has been found. */
    asb_pop_int(s);
    asb_pop_int(s);
}

static void api_007(asb_script_t *s)   /* [  7] FUN_8c0211be  noop_007 (confirmed) */
{
    /* DC: confirmed genuine no-op (empty function body, no params).
     * Ground-truthed via FUN_8c0211be — correct shape already. */
    (void)s;
}

static void api_008(asb_script_t *s)   /* [  8] FUN_8c0211d4  advance_cursor_pair_bank (tentative) */
{
    /* DC: takes no VM operand — advances the API[6] cursor pair's first
     * global by a fixed 0x10-byte stride and resets the second to 0
     * (`DAT_8c147c54 += 0x10; DAT_8c147c50 = 0;`), no stack pops at all.
     * Ground-truthed via FUN_8c0211d4 — correct empty shape already
     * (nothing to pop/push); the cursor pair itself isn't modeled here
     * since its consumer/purpose is still unresolved (see API[6]). */
    (void)s;
}

static void api_009(asb_script_t *s)   /* [  9] FUN_8c021210  format_debug_float_string (tentative) */
{
    /* DC: pops 1 float and formats it into a debug/HUD string via
     * FUN_8c124748 using a fixed template (&DAT_8c13293c), no return
     * value. Ground-truthed via FUN_8c021210. No debug-string/HUD-text
     * system exists on this port to format into, so just pop to keep the
     * stack balanced (previous stub popped nothing — same bug class as
     * API[397] etc.). */
    asb_pop_float(s);
}

static void api_010(asb_script_t *s)   /* [ 10] FUN_8c0211ec  pop_int_discard */
{
    asb_pop_int(s);
}

static void api_011(asb_script_t *s)   /* [ 11] FUN_8c021250  int_to_float */
{
    int32_t v = asb_pop_int(s);
    asb_push_float(s, (float)v);
}

static void api_012(asb_script_t *s)   /* [ 12] FUN_8c021270  float_to_int */
{
    int32_t v = (int32_t)asb_pop_float(s);
    asb_push_int(s, v);
}

static void api_013(asb_script_t *s)   /* [ 13] FUN_8c0212a0  noop_013 (confirmed) */
{
    /* DC: confirmed genuine no-op (empty function body, no params),
     * same as API[7]. Ground-truthed via FUN_8c0212a0 — correct shape
     * already. */
    (void)s;
}

static void api_014(asb_script_t *s)   /* [ 14] FUN_8c021508  spawn_object(x,y,z,flag_b,flag_a,type) -> handle */
{
    /* NOT a player getter -- ground-truthed via FUN_8c021508's real body,
     * which pops (int,int,float,float,float,int) in that exact order and
     * forwards everything into FUN_8c09934a, the confirmed generic
     * actor/GameObject constructor (see todo.md's "FOUND the real spawn
     * function" row and Deep re-pass 14's API[14]/[133] flag). Cross-checked
     * against all 337 real call sites in the level-script corpus via
     * tools/inspect_asb.py: every single site pushes exactly this 6-value
     * shape (3 literal/computed floats immediately followed by 2 small int
     * flags), and several sites immediately STORE the pushed-back result
     * into a local var that is then handed straight to API[15]
     * (link_script) as the target object -- i.e. real scripts rely on this
     * returning a *distinct newly-created* handle, not the player's.
     * Previously this stub unconditionally returned g_asb_player_slot,
     * which meant every one of those 337 call sites was silently aliasing
     * the newly "spawned" object onto the player -- e.g. handing the
     * player's own handle to link_script instead of a fresh object.
     *
     * The DC's type index (uVar3 below, 6th pop) selects a mesh/animation
     * via the object-type descriptor table `_DAT_8c24dab8[type]`, whose
     * on-disk format/index space this port has not reverse-engineered (see
     * the outfit-variant-cluster decline note above) -- so a real visual
     * spawn (matching mesh, animation, AI class, etc.) is not implemented.
     *
     * 2026-07-31 -- **that index space is now identified**, though this
     * handler is deliberately left alone for now. `FUN_8c0c0d4c`'s DYNO
     * spawn loop (see API[225]) builds a type index right before spawning:
     * `FUN_8c0a1914(category, name)` searches a 0x10-stride name cache at
     * 0x8c24dac4 for that string pair and, on a miss, assigns the next id
     * from `_DAT_8c24dabc` and loads the asset via `FUN_8c0bfd46`. So the
     * type index is a *load-order position in a runtime name cache*, not a
     * static id -- and `API[49]`/resolve_resource_handle is that very
     * function, already implemented here, already returning an index into
     * this port's equivalent cache. `asb_named_res_path(type_id)` therefore
     * already resolves the asset path for the handle a script passes here.
     * See todo.md entry "2026-07-31 (17)".
     *
     * **2026-07-31, follow-up: the two ends are now connected.** A type
     * handle that names a real `.AOB` in the mounted archive spawns that
     * model; anything else keeps the placeholder below. The conversion step
     * is `asb_named_res_ahf()`: API[49] stores a *filesystem* path, while
     * every loader here reads through the archive (`aob_load` ->
     * `game_ahf_find_entry`), so the archive-relative path is rebuilt from
     * the script's own (dir, name) pair and kept only if the entry exists --
     * the same resolution `agd_loader.c`'s DYNO spawn uses.
     *
     * The fallback is not a formality: this depends on API[49] having run
     * first, the handle naming a model rather than a texture or an `.ACT`,
     * and the asset living in the archive currently mounted. When any of
     * those does not hold the object is still allocated exactly as before,
     * so no call site loses a handle it used to get.
     *
     * What was already implemented, and still is when no model resolves:
     * allocate a real, distinct GameObject slot at the given position
     * (closing the player-aliasing bug) with no AOB model bound, so it
     * renders/updates as a safe no-op placeholder but is still a valid,
     * independent handle for subsequent script API calls (link_script,
     * get/set_obj_state, ...).
     *
     * Float push/pop order confirmed x,(y=height),z: cross-checked 307
     * literal-constant call sites, 94% have the middle of the 3 pushed
     * floats as the smallest-magnitude value, matching this port's Y-up
     * convention used everywhere else. */
    int flag_b  = asb_pop_int(s);
    int flag_a  = asb_pop_int(s);
    float z     = asb_pop_float(s);
    float y     = asb_pop_float(s);
    float x     = asb_pop_float(s);
    int type_id = asb_pop_int(s);
    (void)flag_a; (void)flag_b;

    ObjectManager *mgr = objman_get_global();
    const char *model = asb_named_res_ahf(type_id);
    GameObject *obj = model
        ? objman_create_from_aob(mgr, model, x, y, z, 1.0f)
        : objman_alloc(mgr);
    if (!obj) {
        asb_push_int(s, -1);
        return;
    }
    if (!model) {
        obj_set_pos(obj, x, y, z);
    } else {
        /* Same correction agd_loader.c's DYNO spawn makes, for the same
         * reason: objman_create_from_aob() auto-plays clip 0 of any
         * same-named .AOA, which is a port-side convenience and not
         * something the DC's constructor does. A script-spawned prop's clip
         * is its *reaction* -- the observed types here are crates and cans
         * -- so it is loaded but left stopped for a script to trigger. */
        obj->anim_playing = 0;
        obj->anim_time    = 0.0f;
    }

    /* First actor this level places at real world coordinates becomes the
     * player-placement anchor (see g_asb_scripted_anchor above for why, and
     * for what it does and does not prove). The 1.0 threshold rejects the
     * `(0,0,0)` of the 259 call sites that spawn at the origin -- the player
     * idiom among them -- without needing an exact float compare. */
    if (!g_asb_scripted_anchor_valid &&
        (fabsf(x) > 1.0f || fabsf(y) > 1.0f || fabsf(z) > 1.0f)) {
        g_asb_scripted_anchor[0] = x;
        g_asb_scripted_anchor[1] = y;
        g_asb_scripted_anchor[2] = z;
        g_asb_scripted_anchor_valid = 1;
        fprintf(stderr, "[asb] spawn_object: scripted anchor set to (%.0f, %.0f, %.0f)\n",
                x, y, z);
        /* The collision tree is loaded by the director script *before* the
         * `_AS` logic script runs, so api_218's placement pass has already
         * been and gone by the time this fires. Re-run it now that there is
         * something better than the estimate to aim at. */
        asb_place_player_on_floor();
    }

    asb_push_int(s, mgr->count - 1);
}

static void api_015(asb_script_t *s)   /* [ 15] FUN_8c021598  link_script */
{
    /* Corrected via this session's automated pop/push audit
     * (tools/pop_push_audit.py) plus a direct re-read of FUN_8c021598:
     * it pops exactly ONE value (the object handle, via FUN_8c0dc150) —
     * not two. The second field it writes into linked_scripts[] is the
     * DC's own incoming CALL_API argument, i.e. the CALLING script's own
     * pointer (every one-arg CALL_API target receives this — confirmed
     * via FUN_8c0dc278's case 7 dispatch). So link_script self-links the
     * currently-running script to the target object; it does not take an
     * explicit second "which script" operand. The previous implementation
     * popped a second (nonexistent) "script_slot" argument — a real
     * stack-imbalance bug, not just a semantic one, since it consumed a
     * value the calling script never pushed. */
    int handle = asb_pop_int(s);
    GameObject *obj = asb_resolve_obj(handle);
    if (!obj) return;
    if (obj->linked_script_count >= 5) {
        fprintf(stderr, "[asb] Too many scripts linked to one object\n");
        return;
    }
    obj->linked_scripts[obj->linked_script_count++] = asb_find_script_slot(s);
    obj->state_machine = 0x35;
}

static void api_016(asb_script_t *s)   /* [ 16] FUN_8c021600  unlink_last_script */
{
    int handle = asb_pop_int(s);
    GameObject *obj = asb_resolve_obj(handle);
    if (obj && obj->linked_script_count > 0) obj->linked_script_count--;
}

static void api_017(asb_script_t *s)   /* [ 17] FUN_8c02169c  get_object_position (tentative) */
{
    /* DC: pops 3 by-ref output slots + 1 object handle, writes obj+0x14/
     * +0x24/+0x34 into them respectively (traced 2026-07-21, todo.md's
     * HP investigation Follow-up 10/13, the destructible-crate handler
     * chain: API[17] runs right after spawning debris via API[14]).
     * Those 3 offsets read like a translation column spaced 0x10 apart
     * — consistent with a per-row-major-4x4-matrix X/Y/Z position triple
     * — so this is most likely a position getter.
     *
     * 2026-07-24 update: IMPLEMENTED for real. Corpus-usage ranking
     * found this is the 4th most-called API in the entire game (279
     * real call sites) and it was popping its 3 output refs and
     * discarding them without ever writing through them — meaning
     * every script variable used as an out-param here was silently
     * staying at its previous/garbage value. Re-read `FUN_8c02169c` to
     * pin down the exact pop order: 4 sequential pops in the code map
     * to `*ref_z = obj+0x34`, `*ref_y = obj+0x24`, `*ref_x = obj+0x14`
     * — i.e. push order (and hence LIFO pop order here) is
     * `(handle, &out_x, &out_y, &out_z)`, popped last-to-first as
     * `ref_z, ref_y, ref_x, handle`. This port's ASB VM already
     * supports exactly this pattern safely: `ADDR_A`/`ADDR_B` push a
     * real pointer into the script's own local-variable frame, and
     * `DEREF_FLT` already reads through such a pointer the same way
     * (`asb_vm.c` case `0x04`) — this API just needs to *write*
     * instead of read, into the frame slot the script will `DEREF_FLT`
     * afterward. Ground-truthed via FUN_8c02169c. */
    void *ref_z = asb_pop_out(s);
    void *ref_y = asb_pop_out(s);
    void *ref_x = asb_pop_out(s);
    int   handle = asb_pop_int(s);
    GameObject *obj = asb_resolve_obj(handle);
    if (obj) {
        if (ref_x) memcpy(ref_x, &obj->pos[0], 4);
        if (ref_y) memcpy(ref_y, &obj->pos[1], 4);
        if (ref_z) memcpy(ref_z, &obj->pos[2], 4);
    }
}

static void api_018(asb_script_t *s)   /* [ 18] FUN_8c02164c  set_object_position */
{
    /* DC: pops (x, y, z, object_ref); forwards the 3 floats into
     * **FUN_8c011130** -- now traced (was "untraced" in an earlier
     * pass): a trivial vector-store utility, `base[0xc]=v[0]`,
     * `base[0x1c]=v[1]`, `base[0x2c]=v[2]`, called here with
     * `base=obj+8`. Since `(obj+8)+0xc = obj+0x14`, `(obj+8)+0x1c =
     * obj+0x24`, `(obj+8)+0x2c = obj+0x34` -- **these are the exact 3
     * fields `API[17]`/`get_object_position` above reads** -- this is
     * unambiguously that getter's direct write counterpart,
     * `set_object_position(x,y,z,obj)`, not merely a debris-scatter
     * velocity setter as the earlier "destructible-crate" framing
     * guessed from limited call-site context (that framing isn't
     * wrong that debris-scatter code is *a* caller, just incomplete
     * about the function's general purpose). 57 real corpus call
     * sites across 49 scripts. Ground-truthed via FUN_8c02164c/
     * FUN_8c011130; see API[17] above for the shared position-field
     * writeup.
     *
     * 2026-07-25 update: IMPLEMENTED, and the previous closing claim
     * here ("No such object-transform system exists on this port, so
     * pop shape was already correct (label-only fix)") is RETRACTED —
     * it was already false when written. `API[17]`/`get_object_position`
     * directly above reads `obj->pos[0..2]` for these exact same 3 DC
     * offsets, so the write counterpart was always implementable; this
     * API just kept discarding all 4 popped values. Found by
     * `tools/wiring_inventory.py`, which ranks stubs by corpus usage
     * *filtered to those whose subsystem actually exists here* —
     * a getter being implemented while its setter twin stays a no-op
     * is exactly the asymmetry that tool was written to surface.
     *
     * Pop order is Z, Y, X, handle, identical to API[17]'s and read
     * straight off the decompile: `FUN_8c02164c` makes 3 sequential
     * `FUN_8c0dc178` (pop float) calls filling a 12-byte stack vec3
     * from its *last* word backwards (`-0xc`, then `-0x10`, then
     * `-0x14`), then one `FUN_8c0dc150` (pop int) for the handle, and
     * hands the buffer to `FUN_8c011130` as `param_2[0..2]` = X, Y, Z.
     * So push order is `(handle, x, y, z)` and LIFO pop order is
     * `z, y, x, handle`. */
    float z      = asb_pop_float(s);
    float y      = asb_pop_float(s);
    float x      = asb_pop_float(s);
    int   handle = asb_pop_int(s);

    GameObject *obj = asb_resolve_obj(handle);
    if (obj) {
        obj->pos[0] = x;
        obj->pos[1] = y;
        obj->pos[2] = z;
    }
}

static void api_019(asb_script_t *s)   /* [ 19] FUN_8c0216ec  set_object_orientation_basis (tentative) */
{
    /* DC: pops 3 floats + 1 object ref; scales the 3 values (each
     * multiplied by a shared constant, `DAT_8c02174c`) and forwards
     * them to **FUN_8c09a69c(x,y,z,obj+8)** -- traced further this
     * pass (was left untraced by the earlier "debris-scatter chain"
     * pass, todo.md HP investigation Follow-up 10/13): despite being
     * genuinely dense FPU-paired-single decompiler noise (not fully
     * unwound field-by-field), it unambiguously calls the confirmed
     * **sin/cos SDK intrinsics** (`FUN_8c1246f8`/`FUN_8c1243b8`, see
     * `API[77]`/`[78]` above) on all 3 input values, then builds a
     * 6-plus-field output structure at `obj+8+0x14` onward from
     * squared/cross-multiplied sin/cos terms -- the textbook shape of
     * constructing a **3D rotation/orientation basis from 3 Euler-like
     * angles**, not a plain vector store. Reads as "set this object's
     * full orientation from 3 (scaled) angles," a richer sibling to
     * `API[18]`/`set_object_position`'s plain 3-float position write
     * on the same `obj+8` transform sub-struct. 49 real corpus call
     * sites across 45 scripts. Ground-truthed via FUN_8c0216ec/
     * FUN_8c09a69c/FUN_8c1246f8/FUN_8c1243b8 (structure, not full
     * field-by-field math). No such object-transform system exists on
     * this port, so pop shape was already correct (label-only fix). */
    asb_pop_float(s);
    asb_pop_float(s);
    asb_pop_float(s);
    asb_pop_int(s);
}

static void api_020(asb_script_t *s)   /* [ 20] FUN_8c021754  get_object_transform_squared (tentative) */
{
    /* DC: pops 4 by-ref slots (3 value output refs + 1 object ref);
     * forwards them to **FUN_8c09a43c(out3,out2,out1,obj+8,obj)** --
     * the identical `obj+8` transform sub-struct base `API[18]`/
     * `set_object_position` and `API[19]`/`set_object_orientation_
     * basis` above already write into -- then squares each of the 3
     * output values in place. Reads as the **getter counterpart** to
     * those 2 setters: retrieves 3 values from the object's transform
     * (position or orientation-basis components, not disambiguated)
     * and returns their squares -- plausibly for a squared-distance/
     * squared-offset comparison the caller does without an expensive
     * sqrt, a pattern already confirmed elsewhere in this corpus (the
     * danger-marker proximity check, `API[181]`'s writeup). Same
     * debris-scatter call-site context as `API[17]`-`[19]` (`todo.md`
     * HP investigation Follow-up 10/13), now framed correctly as a
     * generic transform getter rather than debris-specific. 36 real
     * corpus call sites across 36 different scripts (1:1). Ground-
     * truthed via FUN_8c021754/FUN_8c09a43c (structure, not full
     * field-by-field math).
     *
     * Pop SHAPE corrected 2026-07-29. The sentence above used to end "no
     * such object-transform system exists on this port, so pop shape was
     * already correct (label-only fix)" -- but the shape was NOT correct:
     * it popped four ints, contradicting this comment's own first line.
     * Three sources agree it is 3 refs + 1 handle:
     *
     *   - this comment ("3 value output refs + 1 object ref")
     *   - tools/pop_order_audit.py, from the corpus (36/36 sites)
     *   - the disassembly of a real site, DSO_BIGWINDOW.ASB instr 55-61:
     *       ADDR_A 0x04 ; DEREF_INT ; ADDR_A 0x08 ; ADDR_A 0x0c ;
     *       ADDR_A 0x10 ; CALL_API 20
     *
     * so the handle is pushed first and the three destinations last. The
     * old code popped all four as ints and discarded them, meaning the
     * script's three output slots were never written and every caller read
     * back whatever was there before.
     *
     * Implemented against the same GameObject fields as API[17]/get_object_
     * position, which shares this exact call shape, with the squaring the
     * DC applies. WHICH three scalars is still the open part: FUN_8c09a43c
     * reads them from `obj+8`, the transform sub-struct both API[18] and
     * API[19] write, so it is either the position or the orientation basis
     * -- position is the better-supported reading (API[17] takes the same
     * three from the same place) but is not proven. If it turns out to be
     * the basis, only the three source fields change; the shape above is
     * independent of that question. */
    void *ref_z  = asb_pop_out(s);
    void *ref_y  = asb_pop_out(s);
    void *ref_x  = asb_pop_out(s);
    int   handle = asb_pop_int(s);

    GameObject *obj = asb_resolve_obj(handle);
    if (obj) {
        float sq[3] = { obj->pos[0] * obj->pos[0],
                        obj->pos[1] * obj->pos[1],
                        obj->pos[2] * obj->pos[2] };
        if (ref_x) memcpy(ref_x, &sq[0], 4);
        if (ref_y) memcpy(ref_y, &sq[1], 4);
        if (ref_z) memcpy(ref_z, &sq[2], 4);
    }
}

static void api_021(asb_script_t *s)   /* [ 21] hide_object (tentative, corrected) — FUN_8c0217c0 */
{
    /* CORRECTION (2026-07-22, corpus-usage ranking sweep round 3): was
     * mislabeled a generic "pop_int_discard" — re-traced while tracing
     * API[27] below and it's a real, meaningful write: pops 1 handle and
     * sets `*(char*)(handle+3) = 0`. This is the confirmed object-
     * visibility-toggle byte at `+3` this project already ground-
     * truthed elsewhere (see `API[543]`/`reset_spider_encounter`'s
     * comment: "the confirmed visibility-toggle byte at +3 plus a
     * second byte at +0x1ea"), and `API[22]` immediately below writes
     * the same byte to `1` — a clean hide(0)/show(1) pair. `API[27]`
     * below is the getter counterpart, reading this exact byte back.
     * Ground-truthed via FUN_8c0217c0; see API[27] for the full
     * cross-reference.
     *
     * 2026-07-24 update: wired to a real effect. This is by far the
     * single most-called ASB API in the entire corpus (564 real call
     * sites — more than any other of the 619 entries), yet it was a
     * pure no-op on this port. `GameObject` already has a dedicated,
     * independent `OBJ_FLAG_VISIBLE` bit (`object.h`) that `obj_render`
     * already gates on (`object.c`'s `obj_render`) but that nothing
     * had ever cleared — i.e. the plumbing for exactly this DC field
     * already existed, just never connected to a script call. Clearing
     * it here (rather than reusing `render_mode`) keeps this a genuinely
     * separate flag, matching the real DC's own independent `obj+3` vs
     * `obj+0x1e8` bytes — so a later
     * `show_object`(API[22]) can't accidentally revive an object a
     * different mechanism killed, and vice versa. */
    int handle = asb_pop_int(s);
    GameObject *obj = asb_resolve_obj(handle);
    if (obj) obj->flags &= ~OBJ_FLAG_VISIBLE;
}

static void api_022(asb_script_t *s)   /* [ 22] show_object (tentative, corrected) — FUN_8c0217e4 */
{
    /* CORRECTION: sibling of API[21] above, same visibility-toggle byte
     * at `handle+3`, written `1` instead of `0`. Ground-truthed via
     * FUN_8c0217e4.
     *
     * 2026-07-24 update: wired to `OBJ_FLAG_VISIBLE` (see API[21]'s
     * comment for the full rationale — 339 real corpus call sites, the
     * 4th most-called API overall). */
    int handle = asb_pop_int(s);
    GameObject *obj = asb_resolve_obj(handle);
    if (obj) obj->flags |= OBJ_FLAG_VISIBLE;
}

static void api_023(asb_script_t *s)   /* [ 23] FUN_8c021802  set_anim_flags */
{
    asb_pop_int(s);  /* bitmask */
    asb_pop_ref(s);  /* object ptr (DC: pop_int used as ptr) */
}

/* ------------------------------------------------------------------ */
/* Per-object light binding (API[24], and its siblings [107]/[501])     */
/* ------------------------------------------------------------------ */

/* IMPLEMENTED 2026-08-20 (todo.md (278)).  The "not implemented,
 * deliberately" paragraph in API[24]'s comment above is retracted: it
 * rested on "this port has a single global directional light", and that
 * has not been true since the per-vertex lighting model landed
 * (src/lighting.c, todo.md (69)-(79)).  Two things had to line up:
 *
 *   - The named-light table exists here.  The DC's table (0x8c26edc8,
 *     stride 0x7c, name at +0x70) is filled by FUN_8c0b9df8, and this
 *     port already runs that exact parser as its LGTS reader -- so
 *     g_asw_lights IS that table, names and all (asw_loader.h).
 *   - The effect is ground-truthed, not guessed.  FUN_8c0c7216 overrides
 *     a SUN-type light's gather scalar with obj+0x1c8, the float this
 *     API stores.  See lighting.h for the transcription.
 *
 * The name match is case-insensitive, as the DC's own FUN_8c0dd3a4 is --
 * which matters here, since the corpus spells it both "Sunlight" (194)
 * and "SunLight" (74). */
void asb_bind_object_to_named_light(int handle, const char *name, float value)
{
    if (!name || !name[0]) return;
    GameObject *obj = asb_resolve_obj(handle);
    if (!obj || !obj->aob_model) return;

    for (int i = 0; i < g_asw_lights.count; i++) {
        if (strcasecmp(g_asw_lights.lights[i].name, name) != 0) continue;
        hh_light_bind_sun(obj->aob_model, value);
        fprintf(stderr, "[light] bind '%s' (%s) -> object %d '%s' intensity %g\n",
                g_asw_lights.lights[i].name,
                g_asw_lights.lights[i].type == ASW_LIGHT_SUN ? "SUN" : "non-SUN",
                handle, obj->name[0] ? obj->name : "?", value);
        return;
    }
    /* No such light in this level.  The DC's scan simply falls through
     * without writing anything, so neither does this. */
}

static void api_024(asb_script_t *s)   /* [ 24] FUN_8c021864  bind_object_to_named_light -- was mislabeled "equip_outfit" */
{
    /* CORRECTED 2026-07-29, and the previous body was not merely mislabeled:
     * it was a fabricated effect. The old code swapped the object's AOB for
     * one found by name-matching filenames inside HERO.AHF, which is nothing
     * FUN_8c021864 does. It also load-swapped the whole AHF archive on every
     * call and swapped back -- a real side effect at ~350 corpus call sites.
     *
     * Ground truth: FUN_8c021864 pops (float, name_ref, object) and forwards
     * them to FUN_8c0c69dc, which linear-scans a 0x7c-byte-stride table of
     * named records (count DAT_8c151cb4, base 0x8c26edc8, name at +0x70,
     * compared with the confirmed case-insensitive FUN_8c0dd3a4). On a name
     * match it writes into the *object*:
     *
     *     +0x1c4 = 1.0f          blend weight, snapped fully to the new entry
     *     +0x1c8 = +0x1cc = arg  the popped float
     *     +0x1b0 = &record       the object's currently bound entry
     *
     * FUN_8c0c6a78 is its cross-fading sibling: same match, but sets the
     * weight to 0, moves the old +0x1c8 into +0x1d0 (the "from" slot) and the
     * new value into +0x1cc (the "to" slot), and only re-binds when the
     * record actually differs.
     *
     * What the records are: the table is populated by the Object-composite
     * loader (FUN_8c0bfd46, case 7) via FUN_8c0b9df8, a 19-tag parser whose
     * record carries a name at +0x70, a 4-way type byte at +0x1c set by four
     * mutually exclusive tags, and several Vec3/3-float fields -- the shape of
     * a light definition (type, position, direction, colour).
     *
     * The corpus settles it. Resolving the actual string argument at every
     * call site (ADDR_B operand + data1_size against each script's own string
     * table) gives 308 of ~350 sites passing one of
     *
     *     Sunlight (194)  SunLight (74)  Sunlight_tunnel (20)
     *     Sunlight01 (16)  Sunlight_inside (4)
     *
     * and not one outfit name anywhere. The old label came from the table
     * position alone.
     *
     * Two siblings share this exact binder, found 2026-07-31 by the same
     * corpus-name route -- API[107] applies it to the whole pedestrian
     * crowd at once (it was carrying the wrong label "set_crowd_path"),
     * and API[501] sets the default light that engine-side spawners bind
     * new objects to. See both for the writeups.
     *
     * Not implemented, deliberately: this port has a single global
     * directional light in kamui2.c and no per-object light binding to put
     * this on -- see todo.md's per-object lighting item (API[330]/[331]/[152]).
     * Inventing an effect here is what produced the bug being removed. */
    float       value  = asb_pop_float(s);  /* -> obj+0x1c8/+0x1cc          */
    const char *name   = asb_pop_str(s);    /* matched against record +0x70 */
    int32_t     handle = asb_pop_int(s);    /* object receiving the binding */
    asb_bind_object_to_named_light(handle, name, value);
}

static void api_025(asb_script_t *s)   /* [ 25] FUN_8c0218ac  blend_object_to_named_light -- was mislabeled "play_animation" */
{
    /* CORRECTED 2026-07-31. This used to resolve an object, look up a
     * clip by name (with a substring fallback) and start it. The DC does
     * not touch animation at all.
     *
     * `FUN_8c0218ac` pops (float, name ref, object) and forwards to
     * **FUN_8c0c6a78**, which walks the very same 0x7c-stride named-light
     * table `API[24]`/`bind_object_to_named_light` walks -- name at
     * record+0x70, base `-0x73d91238`, compared with FUN_8c0dd3a4 -- and,
     * for the matching light, guards on `object+0x1b0 != that record`
     * (i.e. do nothing if already bound) before writing
     *
     *     object+0x1c4 = 0
     *     object+0x1d0 = object+0x1c8      (save the current value)
     *     object+0x1cc = <the popped float>
     *
     * So it is the *transition* counterpart of API[24]: start a blend from
     * the object's current named light to another one. Same three-argument
     * shape as API[24], same table, adjacent table slots.
     *
     * The corpus agrees: the last-pushed float is literal **0.1** at 4 of
     * the 7 call sites and 1.0 at one more -- a blend weight. No animation
     * call takes 0.1 as its trailing argument.
     *
     * This port has no named-light system (see API[24], which is a
     * documented no-op for the same reason), so pop the correct shape and
     * do nothing rather than start an animation the DC never starts. */
    (void)asb_pop_float(s);   /* blend weight -> object+0x1cc */
    (void)asb_pop_str(s);     /* light name, matched against record +0x70 */
    (void)asb_pop_int(s);     /* object receiving the transition           */
}

static void api_026(asb_script_t *s)   /* [ 26] FUN_8c0218f4  set_enemy_flag_and_fill_subarray (tentative) */
{
    /* DC: pops (value, ref) -- **`FUN_8c05b92a`, now fully traced**
     * (was untraced in an earlier pass): it linearly scans the
     * confirmed live-enemy table (`DAT_8c14b0bc`/`DAT_8c14b0cc`,
     * `0x4d3c`-byte stride) for the record whose own `enemy+0x1c`
     * object-handle field matches the popped ref, returning that
     * enemy's full record pointer -- the same "resolve object handle
     * to owning enemy record" pattern this project has confirmed
     * elsewhere (e.g. `API[181]`'s writeup). If found, sets a flag at
     * `enemy+0x4d30 = 1` (near the tail of the `0x4d3c`-byte record,
     * alongside other end-of-record per-enemy fields this project has
     * mapped, e.g. the `+0x4cd4` visibility bitmap). **Separately**
     * (using the raw popped ref directly, not the resolved enemy
     * record): reads a `{count, array}` pair at `ref+0x1a8` and, if
     * the popped value doesn't exceed that count, fills every slot of
     * the array (up to `count` entries) with the popped value as a
     * `u16` -- a bulk broadcast-fill, not a single indexed write.
     * Exact purpose of the `+0x1a8` sub-array not identified (no
     * generic object field at that offset was previously documented).
     * 64 real corpus call sites concentrated in only 16 scripts
     * (~4/script), consistent with repeated per-slot/per-enemy calls
     * within specific scripts. Ground-truthed via FUN_8c0218f4/
     * FUN_8c05b92a. No such enemy-record/sub-array system exists on
     * this port, so pop the 2 values to keep the stack balanced
     * (previous stub already did this correctly -- label-only fix). */
    asb_pop_int(s);
    asb_pop_int(s);
}

static void api_027(asb_script_t *s)   /* [ 27] is_object_visible (tentative, closed) — FUN_8c021970 */
{
    /* DC: pops 1 int (object handle), pushes the byte at handle+3.
     * `obj+3`'s meaning is now identified: it's the confirmed object-
     * visibility-toggle byte this project already ground-truthed
     * elsewhere (`API[543]`/`reset_spider_encounter`'s comment), and the
     * exact field `API[21]`/`hide_object` and `API[22]`/`show_object`
     * (immediately above, corrected this pass) write `0`/`1` into. This
     * API is their getter counterpart. Ground-truthed via FUN_8c021970;
     * see API[21]/[22] above for the paired setters.
     *
     * 2026-07-24 update: now reads the real value — API[21]/[22] were
     * wired to `OBJ_FLAG_VISIBLE` this same pass, so this getter reads
     * that same flag back instead of a hardcoded 0 sentinel. */
    int handle = asb_pop_int(s);
    GameObject *obj = asb_resolve_obj(handle);
    asb_push_int(s, (obj && (obj->flags & OBJ_FLAG_VISIBLE)) ? 1 : 0);
}

static void api_028(asb_script_t *s)   /* [ 28] FUN_8c021990  get_object_by_gamedata_id */
{
    /* The most-called implemented handler in the table: **718 corpus call
     * sites**, and it was returning something no consumer on this port can
     * use. Two separate problems, corrected 2026-07-31.
     *
     * 1. It pushed a raw `GameObject*` via `asb_push_ref()`. Every consumer
     *    pops an object handle and feeds it to `asb_resolve_obj()`, which
     *    treats it as an objman slot index and rejects anything past
     *    `mgr->count` — so a pointer always resolves to NULL. Measured, not
     *    inferred: a gdb breakpoint in ANGELA_F1 caught API[34] receiving
     *    handle 1461658080, i.e. this function's own pointer. The result
     *    flows straight into `API[21]`/`hide_object` at 170 sites and
     *    `API[22]`/`show_object` at 100 more (plus 358 stored in a variable
     *    for later use by the same pair) — this port's two most-used
     *    implemented handlers, silently doing nothing at every one of them.
     *
     * 2. The argument is not a slot index. DC (FUN_8c021990): -1 pushes
     *    `_DAT_8c2e1a38`, the player; anything else goes through
     *    **FUN_8c0567f8**, a linear search of the level's object registry —
     *    12-byte records between `DAT_8c14b0ac` and `_DAT_8c23556c`, `+0x00`
     *    u16 id, `+0x02` flags, `+0x04` object pointer — returning 0 when
     *    the id is absent. That registry is built by `FUN_8c0c1de8`, the AGD
     *    **DYNO** loader, from each instance's own u16 id: this port already
     *    parses that field as `AgdDynoInstance.id` (agd_loader.h) but never
     *    spawns objects for those records, so there is nothing to map ids
     *    onto yet. Siblings, for whoever builds it: FUN_8c0568d8 is the
     *    reverse lookup (object -> id, behind API[31]) and FUN_8c056848
     *    resolves by node name.
     *
     * The id branch pushes -1 rather than pretending the id is a slot: the
     * corpus ids are small (0,1,2,3,... at 25-49 sites each) and would
     * collide with unrelated objman slots, slot 0 being Jack, so guessing
     * would hide the wrong object instead of nothing.
     *
     * The obvious next move -- returning the player's real slot for the -1
     * argument, which 35 of the 718 sites use -- was tried, MEASURED, and
     * reverted. It regressed S27_HQ_3 hard: the level's
     * setup section ran four times over (four times the "[aob] not found"
     * lines), the room trigger tables overflowed, and `enter_room` thrashed
     * 24888 times in a 15 s run. The reason is a convention clash this
     * codebase has now been bitten by three times -- the DC returns a
     * *pointer*, which is non-zero for every real object, while this port's
     * handles are slot indices where **0 is Jack**. A script that tests the
     * result for truthiness therefore reads "no object" for the player. So
     * both branches push -1: it is rejected by `asb_resolve_obj` exactly as
     * the old pointer was, and it is non-zero exactly as the old pointer
     * was, which keeps every script's control flow identical.
     *
     * What is actually fixed here is the type: an int handle instead of a
     * pointer smuggled through `asb_push_ref`. The two follow-ups this
     * leaves, in order: build the DYNO id -> GameObject registry, and give
     * object handles a representation whose "none" value is falsy.
     *
     * 2026-07-31, same day: the **first of those two is done**. API[225]/
     * load_room_gamedata now runs the DC's own DYNO spawn loop, so every
     * `.AGD` DYNO id has a real GameObject behind it and this lookup resolves
     * for real (agd_dyno_object_from_id, the port of FUN_8c0567f8). What still
     * pushes -1 is the `id == -1` player branch and any id the current room
     * does not define -- the latter faithfully (the DC's own lookup misses
     * too), the former for the falsy-handle reason above, unchanged. */
    int32_t id = asb_pop_int(s);
    if (id == -1) {
        asb_push_int(s, -1);   /* DC: _DAT_8c2e1a38, the player -- see above */
        return;
    }
    asb_push_int(s, agd_dyno_object_from_id(id));
}

static void api_029(asb_script_t *s)   /* [ 29] FUN_8c0219d4  get_object_ref */
{
    asb_pop_ref(s);
    asb_push_int(s, 0);
}

static void api_030(asb_script_t *s)   /* [ 30] FUN_8c021a0c  get_object_transform_ptr(handle) -> ptr (tentative) */
{
    /* DC: pops 1 int (object handle) and pushes `handle+8` — the exact
     * same offset `API[256]`'s newly-traced `FUN_8c09acc8` writes a
     * rotation matrix into on the player handle specifically, confirming
     * `handle+8` is this engine's generic per-object transform sub-
     * struct offset, not player-specific. This is a raw pointer-
     * arithmetic accessor: "give me a pointer to this object's
     * transform" for a following call to write/read directly (the
     * DSO_* explosive-prop scripts that call this also call `API[504]`/
     * `spawn_static_lights_from_object` and `API[239]` in the same
     * breath — plausibly fetching the transform to position an attached
     * light/effect). 10 real corpus call sites across the same 5 DSO_*
     * scripts as API[504]/[505]/[239]. Ground-truthed via FUN_8c021a0c.
     * No such transform pointer exists on this port, so pop the handle
     * and push a placeholder (previous stub already had the correct
     * shape — label-only fix). */
    asb_pop_int(s);
    asb_push_int(s, 0);
}

static void api_031(asb_script_t *s)   /* [ 31] FUN_8c021a34  find_dyno_object_by_handle (tentative) */
{
    /* DC: pops 1 int (object handle) and forwards to FUN_8c0568d8 --
     * confirmed operating on the **3rd AGD placement table**
     * (`DAT_8c14b0ac`/`_DAT_8c23556c`, `0xc`-byte stride) `API[225]`/
     * `load_room_gamedata`'s spawn loop above already populates via
     * direct name-based spawning -- this project's earlier tracing
     * flagged it as "plausibly the actual `DYNO` instantiation" (the
     * generic dynamic-prop/interactive-scenery placement table). This
     * is the **exact same reverse-lookup shape as `API[344]`/
     * `find_door_by_object_handle`** (scan for the record whose
     * `+4`-offset spawned-handle field matches, return the record's
     * own leading field) -- the `DYNO`-table sibling of that `DOOR`-
     * table lookup. 36 real corpus call sites across 26 scripts.
     * Ground-truthed via FUN_8c021a34/FUN_8c0568d8; see API[225]/
     * `[344]` above for the shared AGD-table writeups.
     *
     * 2026-07-31: IMPLEMENTED. The table now exists -- API[225] builds it
     * (agd_dyno_spawn_all) and this is the reverse of API[28]'s lookup.
     * Two faithful notes: the DC's own miss value is -1 here (unlike
     * FUN_8c0567f8's 0), so the not-found path needs no port-specific
     * decision; and "tentative" in the label refers to the *name*, not the
     * behaviour -- the argument being an object and the result being that
     * object's own leading table field is confirmed by FUN_8c0568d8. */
    int handle = asb_pop_int(s);
    asb_push_int(s, agd_dyno_id_from_object(handle));
}

static void api_032(asb_script_t *s)   /* [ 32] FUN_8c021a58  get_obj_state (obj+0x1e8) */
{
    /* obj+0x1e8. Not a "dead" flag despite what this doc used to imply
     * alongside API[34]: FUN_8c0f2ff4 uses it as an **index** into a
     * 0xa4-stride per-object-type record table (`*(obj+0x1e8) * 0xa4 +
     * base`, handed to FUN_8c0cace2). Stored and returned faithfully;
     * this port does not interpret it. Ground-truthed via FUN_8c021a58.
     *
     * It is also what selects the object's whole per-frame update: the
     * dispatch at the head of FUN_8c0f1d84 (0x8c0f1dae) is a 7-way
     * `cmp/eq #0..#6` on this byte, with 5 and 6 sharing a body and 1
     * returning immediately -- so `set_obj_state(o, 1)` is "stop updating
     * this object" and every other value picks a behaviour. The cue-track
     * sequencer behind ASB event 0x20 (todo.md (174)) sits in the state-0
     * path. Anything above 6 falls through to the same body as 0. */
    int handle = asb_pop_int(s);
    GameObject *obj = asb_resolve_obj(handle);
    asb_push_int(s, obj ? obj->state : 0);
}

static void api_033(asb_script_t *s)   /* [ 33] FUN_8c021a88  set_obj_state (obj+0x1e8) */
{
    /* Pop order (LIFO, matching API[24]'s documented convention): value,
     * then the entity handle (pushed first by the script). All 28 corpus
     * call sites push literal 5 — the same value FUN_8c0208ee forces for
     * a non-base outfit variant, paired with draw mode 2 (see API[84]). */
    int value  = asb_pop_int(s);
    int handle = asb_pop_int(s);
    GameObject *obj = asb_resolve_obj(handle);
    if (obj) obj->state = (uint8_t)value;
}

static void api_034(asb_script_t *s)   /* [ 34] FUN_8c021ab4  start_object_draw_mode_2 -- was mislabeled "kill_object" */
{
    /* CORRECTED 2026-07-31. This was `kill_object`, and it set
     * `render_mode = 2` — this port's "skip update and render" gate. It
     * made 57 script call sites' objects disappear.
     *
     * DC (FUN_8c021ab4 -> FUN_8c0ca764) does not kill anything:
     *
     *     obj+0x1e5 = 2;      // draw path: own matrix + one-shot clip start
     *     obj+0x1d8 = 0;      // clip index -> 0
     *     obj+0x1da = 0;      // clip cursor -> 0
     *     **(obj's +0x1e7-selected clip record) + 1 = <popped byte>;
     *
     * All four values of +0x1e5 render (see object.h). Mode 2 is the one
     * that loads the object's own matrix and fires the one-shot latch at
     * +0x1e4 which starts the clip — so this reads as "put this object on
     * its own animated draw path, rewound to the start".
     *
     * The call sites say the same thing much more plainly than the label
     * did. ANGELA_F1_AS.ASB: set_object_position(obj, 0,0,0) -> API[34]
     * -> link_script(obj). DSO_BARREL.ASB: two position/orientation calls
     * -> API[34] -> more setup. Nothing positions an object, kills it, and
     * then attaches a script to it. 57 call sites, popped byte literal 0
     * (53x) or 1 (4x).
     *
     * Ported as far as this port has structure for: record the draw mode
     * and rewind the animation. Visibility is deliberately left alone. */
    int variant_byte = asb_pop_int(s);  /* -> the selected clip record's +1 */
    int handle       = asb_pop_int(s);
    GameObject *obj  = asb_resolve_obj(handle);
    (void)variant_byte;                 /* no per-clip sub-record on PC yet */
    if (!obj) return;
    obj->dc_draw_mode = 2;
    obj->anim_clip    = 0;              /* DC obj+0x1d8 = 0 */
    obj->anim_time    = 0.0f;           /* DC obj+0x1da = 0 */
}

static void api_035(asb_script_t *s)   /* [ 35] FUN_8c021ae4  set_object_draw_mode_0 -- was mislabeled "show_object" */
{
    /* DC: `obj+0x1e5 = 0` — the shared-global-transform draw path, not
     * "visible". Corrected together with API[34] above; it no longer
     * writes this port's render_mode gate. 3 corpus call sites.
     * Ground-truthed via FUN_8c021ae4. */
    int handle = asb_pop_int(s);
    GameObject *obj = asb_resolve_obj(handle);
    if (obj) obj->dc_draw_mode = 0;
}

static void api_036(asb_script_t *s)   /* [ 36] FUN_8c021b08  play_clip */
{
    int clip_idx = asb_pop_int(s);
    int handle   = asb_pop_int(s);
    GameObject *obj = asb_resolve_obj(handle);
    if (obj) obj_blend_to_clip(obj, clip_idx);
}

static void api_037(asb_script_t *s)   /* [ 37] FUN_8c021b38  get_variant_clip_count */
{
    /* DC: pops 2 ints (the first genuinely unused by the DC body itself),
     * indexes the object type's per-variant array via obj+0x1e7
     * (this port's `outfit_variant`) and returns a u16 field at
     * variant_entry+10. Ground-truthed via FUN_8c021b38, matches
     * todo.md's "get_variant_clip_count" finding. This port has no parsed
     * object-type/variant-array table (see the outfit-variant texture/
     * mesh-swap decline note in todo.md), so the real lookup can't be
     * performed — pop the 2 values and push a 0 "no data" sentinel
     * instead of leaving the stack unbalanced (previous stub did
     * neither, same bug class as API[397] etc.). 0 is a safe default:
     * any script loop bounded by this count (e.g. "for i in 0..count:
     * play_clip(i)") simply never iterates rather than reading garbage
     * clip indices. */
    asb_pop_int(s);
    asb_pop_int(s);
    asb_push_int(s, 0);
}

static void api_038(asb_script_t *s)   /* [ 38] FUN_8c021b84  set_variant_clip_index */
{
    /* DC: pops 2 ints (a variant value, or -1 to resolve a per-type
     * default via the same unavailable lookup as API[37] above), writes
     * the result into obj+0x1da, always pushes 0. Ground-truthed via
     * FUN_8c021b84. obj+0x1da is a distinct field from the already-
     * modeled `outfit_variant` (obj+0x1e7) — previously identified as
     * tied to a DC-specific animation-frame-reset routine
     * (`FUN_8c0207f8`) with no equivalent in this port's simpler
     * obj->anim model (see todo.md's outfit-variant row), so
     * deliberately not added here. Pop the 2 values and push 0 to match
     * the DC's stack shape (previous stub did neither, same bug class
     * as API[397] etc.). */
    asb_pop_int(s);
    asb_pop_int(s);
    asb_push_int(s, 0);
}

static void api_039(asb_script_t *s)   /* [ 39] FUN_8c021be0  set_submeshes_visible_by_tag */
{
    /* Pop order: visibility byte, then a name/tag ref, then the object
     * handle (pushed first by the script, so popped last). DC matches the
     * ref against each submesh's own "tag" string; this port has no
     * separate tag field on AOB surfaces, only the node name already used
     * by the goggles/weapon-visibility switches, so that's reused here. */
    int visible      = asb_pop_int(s);
    const char *tag  = asb_pop_str(s);
    int handle       = asb_pop_int(s);
    GameObject *obj = asb_resolve_obj(handle);
    if (obj && obj->aob_model && tag)
        aob_set_surface_visible_by_name(obj->aob_model, tag, visible);
}

static void api_040(asb_script_t *s)   /* [ 40] FUN_8c021c84  enqueue_struct_copy_job(src) -> job_id (tentative) */
{
    /* DC: pops 1 int (src), forwards it to FUN_8c0a1278(0x8c24d8a8, src,
     * 0) — enqueues a job onto the same generic deferred struct-copy
     * queue already documented at API[41] (dst=fixed 0x8c24d8a8,
     * type=0, a 3-field-struct copy per that type value), pushes the
     * new job's index. Ground-truthed via FUN_8c021c84. That queue
     * isn't modeled on this port, so pop the value and push a 0
     * sentinel (previous stub did neither — same bug class as
     * API[397] etc.). */
    asb_pop_int(s);
    asb_push_int(s, 0);
}

static void api_041(asb_script_t *s)   /* [ 41] FUN_8c021cac  NOT play_sound — see below */
{
    /* Previously labeled "play_sound" from its API-table position alone. Ground
     * truth: FUN_8c021cac pops one int and calls FUN_8c0a12dc(idx), which loops
     * `DAT_8c151860 - 1 - idx` times calling FUN_8c123e20() and then decrements
     * DAT_8c151860 by one — i.e. it removes entries starting at `idx` from a
     * generic deferred-copy job queue (see FUN_8c0a1268 reset / FUN_8c0a1278
     * enqueue{dst,src,type} / FUN_8c0a1340 per-frame apply). Nothing in that
     * queue's fields (dst ptr, src ptr, an int "type" 0/1/2 selecting a 3- or
     * 8-field struct copy) is audio-specific — it looks like a generic
     * "cancel N scheduled struct-copy jobs" call, not a sound trigger. The real
     * ASB->audio API is still unidentified; do not wire this to audio64.c. */
    asb_pop_int(s);
}

static void api_042(asb_script_t *s)   /* [ 42] FUN_8c021cdc  set_broadcast_subarray_flags(object_handle, mode) (tentative) */
{
    /* DC: pops (object_handle, mode), forwards to FUN_8c0ecd2c — reads
     * the confirmed generic per-object `{count, array}` sub-array at
     * `handle+0x1a8` (the exact same field `API[26]`'s writeup already
     * ground-truthed — the "broadcast-fill" target) and bulk-writes a
     * `u16` value into every slot of a 2nd array at that struct's
     * `+0xc` field: `1` when `mode==0`, and (per the truncated body
     * this pass saw) a different value on the other branch. Another
     * entry point into that same confirmed sub-array system, this time
     * gated by a mode flag rather than an unconditional bulk-fill. 3
     * real corpus call sites (`DSO_FUELPUMP.ASB`/`DSO_GAS_BIKE.ASB`).
     * Ground-truthed via FUN_8c021cdc/FUN_8c0ecd2c. No such sub-array
     * system exists on this port, so pop the 2 values (previous stub
     * already did this correctly — label-only fix). */
    asb_pop_int(s);
    asb_pop_int(s);
}

static void api_043(asb_script_t *s)   /* [ 43] FUN_8c021d0c  set_state_machine_byte */
{
    /* Confirmed 2026-07-31, previously uncited: FUN_8c021d0c pops (value,
     * object) and writes `object+0x1ea` -- the same byte API[15]/link_script
     * stamps 0x35 into, which is why this port models it as
     * GameObject.state_machine. Direct setter, nothing else. */
    int value  = asb_pop_int(s);
    int handle = asb_pop_int(s);
    GameObject *obj = asb_resolve_obj(handle);
    if (obj) obj->state_machine = (uint8_t)value;
}

/* The loop API[44]/broadcast_event_to_linked_scripts is built from,
 * lifted out so other subsystems can reach an object's own scripts too --
 * the DC reaches them through the object's +0x18c, which every such
 * caller shares (the mine pool's FUN_8c09d6b0, for one). */
void asb_broadcast_event_to_object(int handle, uint32_t event,
                                   uint32_t arg0, uint32_t arg1)
{
    GameObject *obj = asb_resolve_obj(handle);
    if (!obj || !g_asb_manager) return;
    for (int i = 0; i < obj->linked_script_count; i++) {
        int slot = obj->linked_scripts[i];
        if (slot >= 0 && slot < g_asb_manager->count && g_asb_manager->scripts[slot])
            asb_script_dispatch(g_asb_manager->scripts[slot], event, arg0, arg1);
    }
}

static void api_044(asb_script_t *s)   /* [ 44] broadcast_event_to_linked_scripts(obj, event, arg3, arg4) — FUN_8c021d38 -> FUN_8c0ca93e */
{
    /* DC: pops 4 ints (arg4, arg3, event, then obj — reverse of call
     * order), forwards them to FUN_8c0ca93e, which loops over *every*
     * script slot in `obj`'s confirmed per-object script-slot array
     * (`obj+0x18c`, count at `obj+0x1e0` — the same array `link_script`/
     * `unlink_last_script`/`get_first_linked_script` operate on) and
     * fires each one via the confirmed script-dispatch primitive
     * `FUN_8c0dc278(script, event, arg3, arg4)`. This is the "fire to
     * every linked script" sibling of the existing single-target
     * `fire_event` — reads as **`broadcast_event_to_linked_scripts`**.
     * No return value. Ground-truthed via FUN_8c021d38 -> FUN_8c0ca93e
     * -> FUN_8c0dc278.
     *
     * IMPLEMENTED 2026-08-19 (todo.md (258)). The "no script-instance
     * system to broadcast to on this port" note was true when written
     * and has been stale since `link_script` landed: `GameObject` has
     * carried `linked_scripts[5]`/`linked_script_count` ever since, and
     * `API[164]` already reads slot 0 of that very array.  Broadcasting
     * is then the same `asb_script_dispatch` loop `API[162]` already
     * runs for a single target -- FUN_8c0ca93e walking `obj+0x18c` with
     * the count at `obj+0x1e0` maps onto it one for one. */
    int arg4   = asb_pop_int(s);
    int arg3   = asb_pop_int(s);
    int event  = asb_pop_int(s);
    int handle = asb_pop_int(s);
    asb_broadcast_event_to_object(handle, (uint32_t)event,
                                  (uint32_t)arg3, (uint32_t)arg4);
}

static void api_045(asb_script_t *s)   /* [ 45] FUN_8c021d7c  pause_animated_texture */
{
    /* DC: pops 1 int (handle), forwards to FUN_8c112fc4. Ground-truthed
     * via FUN_8c021d7c. Stack-imbalance fix (previous stub popped
     * nothing — same bug class as API[397] etc.) — see todo.md "animated
     * texture" finding for why the actual pause behavior isn't
     * implemented (needs a per-object animated-surface list this port's
     * AOB/ASW parsers don't build yet).
     *
     * IMPLEMENTED 2026-08-20 (todo.md (281)), and the sentence above is
     * RETRACTED as wrong rather than stale: AOBModel.surf_texa[] is that
     * per-object animated-surface list and has been since the TEXA pass.
     * FUN_8c112fc4 is the exact mirror of API[46]'s FUN_8c113016 -- same
     * walk over the object's sub-objects, same guard, and it sets the
     * byte at sub_object+0x94 to 1 where the other clears it. */
    GameObject *obj = asb_resolve_obj(asb_pop_int(s));
    if (obj && obj->aob_model) aob_texa_pause(obj->aob_model);
}

static void api_046(asb_script_t *s)   /* [ 46] FUN_8c021da0  start_animated_texture(object, hold_delay) */
{
    /* IMPLEMENTED 2026-08-20 (todo.md (281)).
     *
     * FUN_8c021da0 pops two ints and calls FUN_8c113016(object, hold) --
     * note the order: the FIRST value popped is the hold delay, the
     * second is the object.  FUN_8c113016 walks every sub-object of that
     * object (count at model+6, pointer array at model+8), and for each
     * one that has an animated-texture record (the pointer at
     * sub_object+0x94, guarded by a type byte at +0) it clears the pause
     * byte and resets three per-index u16 arrays on the object:
     *
     *     obj+0x1f8[i] = 0            sequence position
     *     obj+0x1fc[i] = 0            tick accumulator
     *     obj+0x200[i] = hold_delay   frames each step is held
     *
     * So this is per-OBJECT and affects all of its animated surfaces at
     * once, and the popped delay is a playback RATE, not a one-shot
     * duration.
     *
     * The blocker the old stub cited ("needs a per-object animated-
     * surface list this port's AOB/ASW parsers don't build yet") was
     * FALSE, not merely stale: AOBModel.surf_texa[] is exactly that
     * list, and aob_surf_vram_now() has been swapping the texture every
     * frame from it for some time -- free-running, because nothing could
     * set a rate or stop it.  That is what these two APIs do.
     * See AOBModel's texa_* fields. */
    int hold   = asb_pop_int(s);
    int handle = asb_pop_int(s);
    GameObject *obj = asb_resolve_obj(handle);
    if (obj && obj->aob_model) aob_texa_play(obj->aob_model, hold);
}

static void api_047(asb_script_t *s)   /* [ 47] FUN_8c021fe4  get_script_slot_4 (tentative, low confidence) */
{
    /* DC: takes no VM operand — pushes a fixed singleton global
     * (DAT_8c14b62c) directly, same call shape as the -1/-2/-3 "current
     * script slot" globals from the fire_event investigation (possibly a
     * 4th such slot, not confirmed). Ground-truthed via FUN_8c021fe4.
     * That global isn't modeled on this port, so push a 0 sentinel
     * (previous stub pushed nothing — same bug class as API[397] etc.). */
    asb_push_int(s, 0);
}

static void api_048(asb_script_t *s)   /* [ 48] FUN_8c022004  random_int */
{
    /* DC: pops 1 int (`max`) and forwards to FUN_8c0b6cc4(0, max) --
     * the engine's real **pseudo-random-integer generator**. Confirmed
     * via full trace: FUN_8c0b6cc4 early-returns `min` unchanged if
     * `max <= min` (a real range guard), otherwise calls
     * `FUN_8c0b6c4c()` -- a classic linear-congruential PRNG step,
     * `_DAT_8c25c208 = iVar2*0xbc8f + iVar1*-0xb14` (wrapping back
     * into positive range via `+0x7fffffff` if it goes non-positive)
     * -- then calls `FUN_8c123c94()`, the confirmed generic SH4/GCC
     * software-division helper (see this doc's AGD-pathfinder
     * self-correction Follow-up), to reduce the raw PRNG output into
     * `[0, max-min)` before adding `min` back -- i.e. the textbook
     * `min + rand() % (max-min)` range-random pattern. `FUN_8c0b6cc4`
     * itself has **61 real callers across the whole corpus**,
     * confirming this is core, foundational engine machinery (weapon
     * spread, enemy AI variance, loot/spawn randomization, etc. would
     * all plausibly route through it) -- this ASB entry point is just
     * one of many native callers, specifically exposing `random_int(0,
     * max)` to scripts. 143 real `CALL_API 48` sites across 45
     * scripts. Ground-truthed via FUN_8c022004/FUN_8c0b6cc4/
     * FUN_8c0b6c4c/FUN_8c123c94. Implemented for real (not just a
     * stack-shape stub): a plain PRNG has no missing-subsystem
     * dependency, so this uses the C library `rand()` rather than
     * porting the exact LCG bit-for-bit -- scripts only observe the
     * distribution/range, not the specific sequence, so an honest
     * substitute RNG is a safe, faithful port here. */
    int32_t max = asb_pop_int(s);
    asb_push_int(s, max > 0 ? rand() % max : 0);
}

static void api_049(asb_script_t *s)   /* [ 49] FUN_8c021330  resolve_resource_handle */
{
    /* DC: pops (name_ref, category_ref), forwards to FUN_8c0a1914(category,
     * name) -- the confirmed named-resource cache this project's font/2D-
     * widget investigation already ground-truthed ("looks up an existing
     * entry by an exact (category-string, name-string) pair... on a cache
     * miss duplicates both strings and calls FUN_8c0bfd46" -- see
     * API[50] below, the actual load call this falls back to). Pushes the
     * resolved handle. **245 real corpus call sites** -- the single
     * most-used previously-unlabeled stub found this session, more than
     * API[176]'s 189 -- confirming this is one of the engine's most
     * fundamental primitives: virtually every named-asset reference
     * (models, textures, sprites, etc.) funnels through this cached
     * lookup. No generic resource-cache system exists on this port, so
     * push a null handle. Ground-truthed via FUN_8c021330/FUN_8c0a1914. */
    /* 2026-07-25: implemented. Args (source order) are (directory, name):
     * 5060HZ.ASB resolves '5060hz\\' + '50hz_option', ANGELA_F1.ASB
     * 'Jack\\' + 'JackActionOutfit'. Both are real paths under the level's
     * OBJECT/ tree once concatenated -- see asb_asset_path(). 125 corpus
     * scripts, all of which previously received a constant 0. */
    const char *name = asb_pop_str(s);
    const char *dir  = asb_pop_str(s);

    char path[512];
    if (!asb_resolve_named(dir, name, path, sizeof(path))) {
        asb_push_int(s, 0);
        return;
    }
    asb_push_int(s, asb_named_res_register(path, dir, name, -1));
}

static void api_050(asb_script_t *s)   /* [ 50] FUN_8c021370  load_named_resource */
{
    /* DC: pops (kind_int, name_ref, category_ref), forwards to
     * FUN_8c0bfd46(category, name, kind) -- the confirmed real asset-file
     * loader this project independently ground-truthed twice before (the
     * FactoryArea-LOD investigation: "the real DC function building
     * 'Object\<name>.aob'"; the font/widget investigation: "presumably
     * the real texture/sprite-asset loader"). The direct load counterpart
     * to API[49]/resolve_resource_handle's cache lookup above -- together
     * these 2 are the engine's central "get me this named asset" pipeline.
     * **242 real corpus call sites**, the 2nd most-used previously-
     * unlabeled stub found this session. No asset-loading-by-name/kind
     * system exists on this port, so pop the 3 values to keep the stack
     * balanced (previous stub already had the correct shape). Ground-
     * truthed via FUN_8c021370/FUN_8c0bfd46. */
    /* 2026-07-25: implemented. Args (source order): (directory, name,
     * role). The role values across the whole corpus are 3 (154 calls),
     * 4, 5, 6 and 93 -- and they track what is being loaded, not where:
     * 3 is always a Jack body model ('Jack\\' + 'JackActionOutfit' /
     * 'JackHalfAction' / 'Jack' / 'JackOnBike'), 4 the bike ('Bike\\' +
     * 'BikeJack'), 5/6/93 the racing OSD widgets ('OSD\\' + 'SpeedMeter'
     * / 'Kph' / 'CounterBack'). So it reads as "load this named resource
     * as role N".
     *
     * Applying a loaded body model to the player is NOT done here --
     * API[24]/equip_outfit already owns that and is implemented. This
     * resolves and registers the resource against its role so the handle
     * is real and the asset is known to exist; that is the honest subset
     * until a role->consumer mapping is ground-truthed for roles 4-93. */
    int         role = asb_pop_int(s);
    const char *name = asb_pop_str(s);
    const char *dir  = asb_pop_str(s);

    char path[512];
    if (!asb_resolve_named(dir, name, path, sizeof(path))) {
        static int warned = 0;
        if (warned < 8) {
            fprintf(stderr, "[asb] load_named_resource: unresolved '%s%s' (role %d)\n",
                    dir ? dir : "", name ? name : "", role);
            warned++;
        }
        return;
    }
    asb_named_res_register(path, dir, name, role);
}

static void api_051(asb_script_t *s)   /* [ 51] FUN_8c0213b0  set_object_type_subrecord_flags_0x1020 (tentative) */
{
    /* DC: pops 1 int (type_id), forwards to FUN_8c0a16b0, a sibling of
     * API[52]'s `FUN_8c0a172c` above operating on the same confirmed
     * object-type descriptor table (`_DAT_8c24dab8`). Walks every
     * currently-loaded LOD/variant sub-object of the type (same
     * `count`/`array` shape as API[52]'s writeup), and for each one
     * passing a status-byte gate (`sub_obj[0] == 0`), walks a *nested*
     * `0x10`-byte-stride array within it (count at `sub_obj+100`,
     * array at `sub_obj+0x68`) and ORs flag bits `0x1020` into each
     * entry's `u16` field -- a deeper substructure than API[52]'s
     * plain byte scale, plausibly per-bone or per-submesh flags rather
     * than a whole-object field. No string evidence and no other
     * corpus reference to the `0x1020` bit pattern to disambiguate
     * further. 127 real corpus call sites across only 19 scripts (a
     * high ~6.7-hits-per-script average, unlike most single-use APIs
     * this session), consistent with being called from inside a loop
     * within those specific scripts. Ground-truthed via FUN_8c0213b0/
     * FUN_8c0a16b0. No such system exists on this port, so pop the
     * value to keep the stack balanced (previous stub already did
     * this correctly -- label-only fix).
     *
     * **Added 2026-07-31 (todo.md entry 20)**: the nested 0x10-byte
     * record is a **surface/material descriptor** -- FUN_8c09934a (the
     * confirmed 2D sprite builder) and FUN_8c02eaac (a renderer) walk
     * the same `sub+0x68` array and dereference its u16 at +0xc as an
     * index into a pointer table, i.e. a texture lookup. So this ORs
     * two render flags onto every surface of every sub-object of a
     * type. `0x1020` remains **unresolved**: it is the only occurrence
     * of that constant in the entire ROM decompile, so it is two
     * separately-used bits combined, and no consumer testing either bit
     * was found (FUN_8c02e5cc clears bits 0/1 of the same word every
     * frame via `&= 0xfffc`, which says nothing about 0x20/0x1000).
     * Usage split: 120 of the 127 sites are the idiom
     * `API[51](API[105](i))` + `API[106](i, ...)`; the other 7 pass a
     * literal slot from mode-5 scripts (S22_GS, S27_HQ_1, S28_30_HQ_4,
     * S41_46_BANK, S48_HQ_1). This API is therefore **general**, not
     * part of that table's cluster -- the tentative label above was
     * descriptively accurate all along. */
    asb_pop_int(s);
}

static void api_052(asb_script_t *s)   /* [ 52] scale_object_type_byte_field(type_id, factor) (tentative) — FUN_8c0213d4 -> FUN_8c0a172c */
{
    /* DC: pops 1 float (factor) + 1 int (type_id), forwards them to
     * FUN_8c0a172c, which looks up the type in the confirmed object-
     * type descriptor table (`_DAT_8c24dab8`, the same one `API[55]`/
     * `add_object_lod_level` and `API[488]` manage) and walks *every*
     * currently-loaded sub-object across all of that type's LOD/variant
     * entries: for each one passing a validity gate (`sub_obj[0x88] !=
     * 0`), it multiplies an existing byte field (`sub_obj[0x89]`, cast
     * to float) by `factor` and writes the result back as a byte. Reads
     * as a **bulk scale of some per-instance byte value (candidates:
     * alpha/opacity, brightness) across every live instance of an
     * object type** — not confirmed by any string. No return value.
     * Ground-truthed via FUN_8c0213d4 -> FUN_8c0a172c (todo.md's "Deep
     * re-pass 3" thin-wrapper find, resolved further this session). No
     * such system exists on this port, so pop the correct shape
     * (previous stub popped nothing — same bug class as API[397] etc.). */
    asb_pop_float(s);
    asb_pop_int(s);
}

static void api_053(asb_script_t *s)   /* [ 53] FUN_8c02140c  register_and_revive_object_triple (tentative) */
{
    /* DC: pops 3 ints (object handles), forwards to FUN_8c092ba0 — now
     * traced: registers the 3 handles into a growable 0xc-byte-stride
     * table, then calls `FUN_8c0ca764(handle, 1)` on each — which
     * resets the confirmed death-state field (`handle+0x1e5`, this
     * project's boss-encounter writeup ground truth) to `2` and zeroes
     * 2 adjacent u16 fields (`+0x1d8`/`+0x1da`) — reads as "reset to
     * alive/default combat state," i.e. a revive/reset primitive.
     * Plausibly a squad-spawn-and-reset call for a group of 3 linked
     * enemies. **0 real corpus call sites** — never invoked by any of
     * the 297 scripts in this project's corpus, so this is dead/unused
     * script surface, not something any real level actually triggers.
     * Ground-truthed via FUN_8c02140c/FUN_8c092ba0/FUN_8c0ca764. No
     * such registration/revive system exists on this port, so pop the
     * 3 values (previous stub already did this correctly — label-only
     * fix). */
    asb_pop_int(s); asb_pop_int(s); asb_pop_int(s);
}

static void api_054(asb_script_t *s)   /* [ 54] FUN_8c021448  init_object_lod_chain */
{
    /* DC: pops 1 float + 2 ints, forwards to FUN_8c098a04 -- re-traced
     * 2026-07-17 with fresh context from API[55]/add_object_lod_level
     * just below: given a type index into `_DAT_8c24dab8`, allocates a
     * new 0x10-byte sub-record at that type's `+0x4c` offset holding TWO
     * parallel N-element arrays (N from one of the popped ints) --
     * array 1 is self-seeded with the type record's own address at
     * index 0 and zeroed elsewhere; array 2's index 0 is seeded from the
     * other popped values (plausibly the initial LOD distance
     * threshold, matching the popped float). This is a very close
     * structural match to `+0x4c` being the LOD-chain header
     * `add_object_lod_level`/API[55] walks to find "the next free slot"
     * and hard-errors past "the type's max" on -- i.e. **API[54] is the
     * LOD chain's own initializer/allocator** (create N empty slots),
     * and API[55] is what fills each slot in with real geometry
     * afterward. Not confirmed with total certainty (the count/threshold
     * argument mapping has the same FPSCR-branch ambiguity seen
     * elsewhere in this corpus), but a much better-grounded reading than
     * "murky, no evidence" from the earlier pass. Ground-truthed via
     * FUN_8c021448/FUN_8c098a04. No object-type/LOD table exists on this
     * port; pop the correct shape (previous stub popped nothing — same
     * bug class as API[397] etc.). */
    asb_pop_float(s);
    asb_pop_int(s); asb_pop_int(s);
}

static void api_055(asb_script_t *s)   /* [ 55] FUN_8c021490  add_object_lod_level */
{
    /* Completing a trace left "untraced": FUN_8c0c066c looks up an
     * object-TYPE record in the type-descriptor table `_DAT_8c24dab8`
     * (the same table FUN_8c0bfd46 -- see below -- populates when it
     * creates a new type record), walks that type's existing LOD
     * (level-of-detail) variant chain to find the next free slot,
     * hard-erroring "Error: Trying to load more LOD levels" past the
     * type's max, then calls FUN_8c0bfd46 to actually parse a new LOD's
     * "Object" file data and links the result into the chain.
     *
     * FUN_8c0bfd46 itself is a ~250-line "Object" sub-object-stream
     * parser this session separately found and partially traced (during
     * the ASW/level-lighting investigation) but never placed in this
     * table -- it's the per-object-type geometry loader this whole LOD
     * subsystem is built on, matching `src/aob_loader.c`'s AOB parsing
     * at a conceptually similar level but for the DC's own runtime
     * object-record format, not necessarily the same on-disk format.
     *
     * Ground-truthed via FUN_8c021490/FUN_8c0c066c. No object-type/LOD
     * table exists on this port, so pop the correct shape to keep the
     * stack balanced (previous stub popped nothing — same bug class as
     * API[397] etc.); behavior not implemented. */
    asb_pop_float(s);
    asb_pop_int(s);
    asb_pop_ref(s);
    asb_pop_ref(s);
}

static void api_056(asb_script_t *s)   /* [ 56] FUN_8c0212aa  string_copy */
{
    /* CORRECTED 2026-07-25 -- this is not a string copy.
     *
     * FUN_8c0212aa pops 2 refs and forwards them to FUN_8c0bc854, which
     * builds a path out of the literals `"Object\\"` + arg1 + arg2 +
     * `".asw"` (recovered from ROM at 0x8c13d5fc and 0x8c13d9fc), opens it
     * "rb" -- failing with the embedded string "ERROR: Static file not
     * found!" -- and then runs a 19-case tag dispatch loop that includes
     * FUN_8c0bbaa0, the confirmed BSPG collision parser. That is the .ASW
     * level loader, which this port already implements in
     * src/asw_loader.c. The old "string_copy" label came from the pop
     * shape alone.
     *
     * Args (source order): (directory, name), the same convention as
     * API[49]/[50] -- ANGELA_F1.ASB asks for 'AngelasPlace\\' +
     * 'E1_Angela_Indoor'. 73 corpus scripts.
     *
     * NOT LOADED HERE, deliberately. The level scene already auto-loads
     * "the first .ASW in the archive" at startup, which is a guess; this
     * API is the script saying which one it actually wants. Swapping to a
     * different one mid-run needs the scene teardown that lives in
     * src/game_main.c, which carries long-running uncommitted user work.
     * So this resolves the entry, and reports when the script's choice
     * disagrees with what was auto-loaded -- which is the information
     * needed to decide whether the auto-load guess is even wrong. */
    const char *name = asb_pop_str(s);
    const char *dir  = asb_pop_str(s);
    if (!name || !*name) return;

    char want[512];
    snprintf(want, sizeof(want), "%s%s.ASW", dir ? dir : "", name);
    for (char *p = want; *p; p++) if (*p == '/') *p = '\\';

    int wlen = (int)strlen(want);
    const char *entry = NULL;
    int ec = game_ahf_entry_count();
    for (int i = 0; i < ec && !entry; i++) {
        const char *p = game_ahf_entry_path(i);
        if (!p) continue;
        int plen = (int)strlen(p);
        if (plen >= wlen && strcasecmp(p + plen - wlen, want) == 0) entry = p;
    }

    static int logged = 0;
    if (logged >= 8) return;
    logged++;
    if (!entry) {
        fprintf(stderr, "[asb] load_static_asw: '%s' not in the current archive\n", want);
        return;
    }
    const char *cur = asw_current_path();
    if (cur && strcasecmp(cur, entry) == 0)
        fprintf(stderr, "[asb] load_static_asw: '%s' (already loaded)\n", entry);
    else
        fprintf(stderr, "[asb] load_static_asw: script wants '%s', loaded is '%s'\n",
                entry, cur ? cur : "(none)");
}

static void api_057(asb_script_t *s)   /* [ 57] load_backdrop(prefix_ref, name_ref) -- FUN_8c0212dc */
{
    /* DC: FUN_8c0212dc pops 2 values off the shared VM stack (FUN_8c0dc162,
     * the generic stack-pop primitive) and forwards them straight into
     * FUN_8c0b9a24(prefix, name), the Backdrop (.abd) file loader -- see
     * AGENTS.md's "FUN_8c0bdd40's 27-tag SubObject dispatch" section for
     * the full writeup. Confirmed via 44 real corpus call sites; S22_GS.ASB's
     * own call (instr 162) is immediately preceded by two ADDR_B pushes
     * (0x84, then 0x90) resolving to the literal strings "Backdrop\\" and
     * "Backdrop_Gasstation" in that script's own data2 section -- LIFO pop
     * order confirms FUN_8c0b9a24 receives (prefix="Backdrop\\",
     * name="Backdrop_Gasstation"), matching this port's own already-
     * hex-dumped BACKDROP_GASSTATION.ABD exactly. No .abd loader exists on
     * this port yet, so this stays a pop-only no-op for now -- not a guess,
     * just unimplemented infrastructure. */
    const char *name_ref   = asb_pop_str(s);  /* e.g. "Backdrop_Gasstation" (popped first = pushed last) */
    const char *prefix_ref = asb_pop_str(s);  /* e.g. "Backdrop\\" -- unused: game_ahf_find_entry()'s
                                                               * filename-only fallback resolves the real archive
                                                               * entry (e.g. "OBJECT\BACKDROP\BACKDROP_GASSTATION.ABD")
                                                               * from just the base name below, so the exact directory
                                                               * reconstruction FUN_8c0dd362/FUN_8c0dd2f2/FUN_8c0dd390
                                                               * would do on real DC is unneeded here. */
    (void)prefix_ref;
    if (name_ref && name_ref[0]) {
        char search[300];
        snprintf(search, sizeof(search), "%s.ABD", name_ref);
        asw_clear_backdrop();
        if (game_ahf_find_entry(search)) {
            int size = game_ahf_entry_size();
            const uint8_t *data = (const uint8_t *)game_ahf_entry_data();
            if (data && size > 0) abd_parse(data, size, &g_backdrop);
        }
    }
}

static void api_058(asb_script_t *s)   /* [ 58] save_checkpoint_snapshot (tentative) — FUN_8c02ab84 -> FUN_8c0dc9a8 */
{
    /* DC: takes no VM operand — forwards the calling script's own pointer
     * into FUN_8c0dc9a8. Gated on a real bitfield-array flag check
     * (`FUN_8c07100c(0xbc, 0)`): returns early when set.
     *
     * CORRECTED 2026-08-12 (todo.md (180)): that early return is not
     * "avoiding a redundant snapshot". Bank 0xbc bit 0 is now named — it is
     * the S52 bomb-countdown flag, set by S52_FA.ASB and cleared by
     * S52_BOMB_SEWER_6.ASB, and every one of its 9 corpus sites is in that
     * one chapter. So this is a deliberate ban: while a bomb is ticking,
     * checkpointing is refused, because restoring a checkpoint would rewind
     * the timer. Three more behaviours hang off the same flag — see the
     * numbered-flag block for ids 4/5/6, which carry the live countdown
     * across a level load, and the hardcoded "S52_FA" respawn branch in
     * FUN_8c07330c.
     *
     * It then copies a large amount
     * of engine state into a dedicated save buffer: player position
     * (`_DAT_8c2e1ab0`/`b4`), camera-adjacent floats, and — via raw
     * `memcpy` — the *exact* `0x1840`-byte and `0x40`-byte buffers
     * `FUN_8c070f60`/`API[271]` resets, a `0x1400`-byte block, several
     * small fixed blocks, and both `0x800`-byte halves of the confirmed
     * switchable resource-limit table (`_DAT_8c246340`'s two bases,
     * `API[313]`/`get_resource_limit`'s underlying data). Reads as a
     * **full engine-state checkpoint/save snapshot** — no return value.
     * Ground-truthed via FUN_8c02ab84 -> FUN_8c0dc9a8. No save/checkpoint
     * system exists on this port, so this stays a no-op. Correct empty
     * shape already. */
    (void)s;
}

static void api_059(asb_script_t *s)   /* [ 59] FUN_8c02ab98  set_global_script_id */
{
    asb_pop_int(s);
}

static void api_060(asb_script_t *s)   /* [ 60] FUN_8c021efc  get_resource_squared_components (tentative) */
{
    /* DC: pops 3 output-pointer slots + 1 ref (a resource name/key),
     * looks up a record via the already-known FUN_8c0a8448, and — if
     * found — writes 3 squared components from it into the 3 output
     * pointers. Ground-truthed via FUN_8c021efc (todo.md's "look up a
     * named vector/color resource and return its component-wise
     * squares" find). Same situation as API[130]/[140]'s squared-
     * magnitude pair: the source record's exact layout isn't confirmed,
     * so the write isn't attempted — pop the 4 values only (previous
     * stub popped nothing — same bug class as API[397] etc.). */
    asb_pop_int(s); asb_pop_int(s); asb_pop_int(s);
    asb_pop_ref(s);
}

static void api_061(asb_script_t *s)   /* [ 61] FUN_8c0220a8  init_counter_widget(charset, ...) */
{
    /* DC: pops 1 ref + 8 ints, the last of which indexes a fixed
     * 0xc38-byte-stride table at 0x8c209820 before forwarding everything
     * to FUN_8c047d88 (real base confirmed: iVar9*0xc38 + 0x8c209820,
     * refining todo.md's "Deep re-pass 3" 0xc38-table cluster guess).
     * FUN_8c047d88 links the new slot to an object *type* via the
     * already-confirmed _DAT_8c24dab8 type-descriptor table, resolves a
     * glyph-metrics sub-table (_DAT_8c238930, same neighborhood as the
     * Intermission loading-screen font code), stamps a start/end-time
     * pair off the live game-clock global _DAT_8c23fca4, hardcodes 6/3
     * decimal-place multipliers (1e5/1e3), and calls FUN_8c047b1c to
     * build a per-string letter-position lookup table — overall shape
     * of a timed numeric/text HUD counter (e.g. mission timer or
     * license-race score/lap counter — 4 of 28 corpus callers are
     * LICENCE_*01 race scripts; remaining 24 are one-per-level level
     * scripts, consistent with a one-time per-level widget init). The
     * record's inner 96-slot sub-array (0..0xc00) is filled via
     * FUN_8c123c94/FUN_8c123b38 (compiler __divsi3-class runtime
     * helpers, not sin/cos despite the bare zero-arg call shape) with
     * illegible per-slot operands — not confidently resolved. Not
     * implemented (no HUD counter-widget system on this port); pop the
     * 9 values to keep the stack balanced (previous stub popped
     * nothing — same bug class as API[397] etc.). */
    asb_pop_ref(s);
    for (int i = 0; i < 8; i++) asb_pop_int(s);
    /* **Confirmed 2026-07-31 (todo.md entry 23)**, "(tentative)"
     * dropped: the popped ref is a **glyph charset**. Across the corpus
     * 27 of 28 sites pass '0123456789:' -- digits plus a colon, i.e. a
     * clock/timer face -- and the 28th passes the full set
     * " ABCDEFGHIJKLMNOPQRSTUVWXYZ.-!0123456789=+)=[]'&?:/%#". A widget
     * told which glyphs it may draw is a counter/timer widget; that is
     * independent of the field-layout reasoning above and agrees with
     * it. */
}

static void api_062(asb_script_t *s)   /* [ 62] FUN_8c022140  hud_set_value */
{
    /* pop u16, u16, int (3 stack args) */
    asb_pop_int(s);
    asb_pop_int(s);
    asb_pop_int(s);
}

static void api_063(asb_script_t *s)   /* [ 63] FUN_8c022194  set_counter_widget_field_b(slot, a, b) (tentative) */
{
    /* DC: pops 2 ints + 1 table-index int, forwards to FUN_8c047c78 on
     * the same 0xc38-stride table as API[61]. Ground-truthed via
     * FUN_8c022194. Pop the 3 values (previous stub popped nothing —
     * same bug class as API[397] etc.). */
    asb_pop_int(s); asb_pop_int(s); asb_pop_int(s);
}

static void api_064(asb_script_t *s)   /* [ 64] FUN_8c0221e4  set_counter_widget_field(slot, value) (tentative) */
{
    /* DC: pops 1 int + 1 table-index int, forwards to FUN_8c047ca8 on
     * the same 0xc38-stride table as API[61]. Ground-truthed via
     * FUN_8c0221e4. Pop the 2 values (previous stub popped nothing —
     * same bug class as API[397] etc.). */
    asb_pop_int(s); asb_pop_int(s);
}

static void api_065(asb_script_t *s)   /* [ 65] FUN_8c022228  set_counter_digit_scale(slot, digits_a, digits_b) (tentative) */
{
    /* DC: pops 2 ints + 1 table-index int, forwards to FUN_8c047cbc —
     * now traced: on the same `0xc38`-stride table as `API[61]`/
     * `init_counter_widget` (confirmed base `0x8c209820`), computes 2
     * power-of-10 place-value multipliers (`slot+0xc18 = 10^(digits_a-1)`,
     * `slot+0xc1c = 10^(digits_b-1)`) — the exact shape of a decimal-
     * digit-count-to-max-value conversion for a numeric display (e.g.
     * "3 digits" -> scale 100). This favors `API[61]`'s "counter widget"
     * framing over `API[66]`'s neighboring "FX-emitter slot" framing for
     * this same table — an unresolved tension between the 2 existing
     * labels this pass doesn't attempt to settle (both may be correct
     * for different fields of a dual-purpose slot struct). All 1 real
     * corpus call site is (like `API[66]`) in `CONSOLE.ASB`'s dead debug
     * overlay setup. Ground-truthed via FUN_8c022228/FUN_8c047cbc. Pop
     * the 3 values (previous stub already did this correctly — label-
     * only fix). */
    asb_pop_int(s); asb_pop_int(s); asb_pop_int(s);
}

static void api_066(asb_script_t *s)   /* [ 66] FUN_8c022278  counter_widget_newline(slot) */
{
    /* DC: pops 1 int (table-index slot), resolves the `0xc38`-stride
     * counter-widget struct (base `0x8c209820`, same table as
     * API[61]/[64]/[67]-[70]) and calls FUN_8c047d4e(widget), which:
     *   widget->cursor_x (+0xc0c) = widget->column (+0xc14) * widget->glyph_advance (+0xc04)
     *   widget->cursor_y (+0xc10) = widget->cursor_y (+0xc10) + widget->row_height (+0xc08)
     * via the tiny 2-field setter FUN_8c047c56. I.e. this resets the
     * draw cursor's X back to a fixed left-margin column (the value
     * API[64]/`FUN_8c0221e4` stores at +0xc14) and steps Y down by one
     * row — a real "move to the next line" primitive for the counter-
     * widget text system, not a per-slot initializer.
     *
     * **Directly confirmed by CONSOLE.ASB's own call sequence**
     * (`tools/inspect_asb.py` dump), which repeats this exact pattern
     * once per debug-stat row: `API[69]` (draw the label string) ->
     * `API[74]`/`push_null_variant` (unrelated VM stack bookkeeping)
     * -> `API[67]` (draw the int value) -> `API[66]` (this one) ->
     * next row. That's "draw label, draw value, newline" repeated 50x
     * for the console overlay's 50 stat rows — leaves no doubt this is
     * a cursor-advance call, not FX-emitter or particle-system
     * machinery.
     *
     * 2026-07-24: corrects the earlier "init_fx_emitter_slot
     * (tentative)" label, which was a wrong guess made before
     * FUN_8c047d4e's own body (writes `+0xc0c`/`+0xc10`, the same
     * cursor fields FUN_8c048178's glyph-draw reads/advances) was
     * directly read. This closes API[65]'s previously-flagged
     * "unresolved tension" for real: every API in the 61-70 range
     * belongs to one counter-widget text system, no FX-emitter framing
     * survives anywhere in the cluster. Ground-truthed via
     * FUN_8c022278/FUN_8c047d4e/FUN_8c047c56. Pop the value (previous
     * stub popped nothing — same bug class as API[397] etc.). */
    asb_pop_int(s);
}

static void api_067(asb_script_t *s)   /* [ 67] FUN_8c0222ac  draw_int_to_counter_widget(value, slot) */
{
    /* DC: pops 1 int (value) + 1 int (table-index slot), resolves the
     * slot's `0xc38`-stride counter-widget struct (base confirmed
     * `0x8c209820`, same table as API[61]/`init_counter_widget`) and
     * calls FUN_8c048376(widget, value, 1) — **not a field setter**,
     * a real draw call: FUN_8c048376 walks `value` digit-by-digit
     * (handling a leading `-` and fixed-width zero/space padding via
     * the widget's own `+0xc18`/`+0xc20` fields) and calls
     * FUN_8c048178(widget, glyph_char) per digit, which builds a
     * screen-space quad and submits it to real PowerVR2 hardware via
     * `FUN_8c010744` (the shared TA vertex-submission primitive, see
     * `todo.md`'s 2026-07-24 follow-up under the Backdrop/`.abd`
     * thread). I.e. this API renders `value` as on-screen digits into
     * counter-widget `slot`, immediately, in software — not a data
     * update consumed later by some other renderer. All 47 real corpus
     * call sites are in the single dead-setup path of `CONSOLE.ASB`
     * (`todo.md`'s "found a real dev debug-console overlay" row),
     * consistent with this being the live-value draw call for that
     * overlay's 50 numeric stat labels (`DRAWN TRI`, `FPS`, etc.).
     * Un-tentativized and relabeled from "set_fx_emitter_slot_int_field"
     * — that framing was a wrong guess (no such field exists; the
     * callee draws text). Pop the 2 values (previous stub popped
     * nothing — same bug class as API[397] etc.). */
    asb_pop_int(s); asb_pop_int(s);
}

static void api_068(asb_script_t *s)   /* [ 68] FUN_8c0222f0  draw_float_to_counter_widget(value, slot) */
{
    /* DC: pops 1 float (value) + 1 int (table-index slot), forwards
     * to FUN_8c0484a0(value, widget) on the same 0xc38-stride
     * counter-widget table as API[61]/[67]. Also a real draw call, not
     * a field setter: FUN_8c0484a0 splits `value` into integer and
     * fractional parts (using the widget's own `+0xc1c` decimal-place
     * count) and calls FUN_8c048376 twice (integer part, then
     * fractional part) with a literal `.` glyph between them — i.e.
     * renders `value` as "123.45"-style text via the same glyph-quad/
     * PowerVR2-TA chain as API[67] above. Relabeled from
     * "set_counter_widget_field_c" (the "counter widget" half of the
     * old name was already correct; "field_c" undersold it — it's the
     * float-draw entry point, sibling to API[67]'s integer-draw).
     * Ground-truthed via FUN_8c0222f0/FUN_8c0484a0. Pop the 2 values
     * (previous stub popped nothing — same bug class as API[397]
     * etc.). */
    asb_pop_float(s);
    asb_pop_int(s);
}

static void api_069(asb_script_t *s)   /* [ 69] FUN_8c022334  draw_string_to_counter_widget(text_ref, slot) */
{
    /* DC: pops 1 ref (string) + 1 int (table-index slot), forwards to
     * FUN_8c04854a(widget, string) on the same `0xc38`-stride counter-
     * widget table as API[61]/[67]/[68]. A real draw call: FUN_8c04854a
     * is a plain per-character loop calling FUN_8c048178(widget, *c)
     * for each byte of the string until the NUL terminator — i.e.
     * renders arbitrary text (not just numbers) into the widget via
     * the same glyph-quad/PowerVR2-TA chain as API[67]/[68]. Same
     * `CONSOLE.ASB`-dead-code-only usage pattern as API[67] above (47
     * real corpus call sites, all in that one script's unreachable
     * setup path) — plausibly the draw call for the overlay's non-
     * numeric labels/units. Relabeled from
     * "set_fx_emitter_slot_name_field" — that framing was a wrong
     * guess (no such field exists; the callee draws text, same
     * correction as API[67]). Ground-truthed via
     * FUN_8c022334/FUN_8c04854a. Pop the 2 values (previous stub
     * popped nothing — same bug class as API[397] etc.). */
    asb_pop_ref(s);
    asb_pop_int(s);
}

static void api_070(asb_script_t *s)   /* [ 70] FUN_8c022378  reset_counter_widget_slot(slot) */
{
    /* DC: pops 1 int (table index), forwards it to FUN_8c047ff0 on the
     * same 0xc38-stride counter-widget table as API[67]-[69] above.
     * Ground-truthed via FUN_8c022378/FUN_8c047ff0: rebuilds the
     * widget's PowerVR2 polygon header (ISP/TSP/TCW control words for
     * the font material), re-priming its hardware draw state ready for
     * a fresh API[67]/[68]/[69] call. Un-tentativized (label was
     * already correct). Pop the value (previous stub popped nothing —
     * same bug class as API[397] etc.).
     *
     * 2026-07-24 self-correction: an earlier pass in this same session
     * described this function as zeroing "the widget's live glyph
     * count" via `DAT_8c151c80 = 0`. That was wrong — tracing
     * `DAT_8c151c80` project-wide (19 real references, spanning the
     * SubObject mesh-renderer family, the Backdrop renderer, the
     * debug-line utility, the font/glyph-draw entry points, AND the
     * near-plane clip-interpolation helper `FUN_8c010946`) shows it is
     * a shared GLOBAL vertex-color-FORMAT flag, not any one widget's
     * per-instance counter: `FUN_8c0c3fa4` (the ground-truthed
     * SubObject renderer) sets it to 0 or 1 depending on whether the
     * mesh has real per-vertex packed-byte color data, and
     * `FUN_8c010946` branches on it to decide whether a clipped
     * vertex's color should be reconstructed from 4 interpolated ARGB
     * bytes (mode 0) or from a single interpolated float
     * intensity/alpha value (mode 1). This function setting it to 0
     * before drawing text is just "font glyphs use the packed-ARGB
     * color path," unrelated to any text/glyph counting. See
     * `todo.md`'s PowerVR2-TA-vertex-submission thread for the full
     * writeup. */
    asb_pop_int(s);
}

static void api_071(asb_script_t *s)   /* [ 71] FUN_8c0223ac  forward_second_arg_to_0x123eb8 (tentative, low confidence) */
{
    /* DC: pops 2 ints (the first discarded, the second forwarded to
     * FUN_8c123eb8), no return value. Ground-truthed via FUN_8c0223ac.
     * Pop the 2 values (previous stub popped nothing — same bug class
     * as API[397] etc.). */
    asb_pop_int(s);
    asb_pop_int(s);
}

static void api_072(asb_script_t *s)   /* [ 72] FUN_8c02243e  pop_discard */
{
    asb_pop_int(s);
}

static void api_073(asb_script_t *s)   /* [ 73] FUN_8c02245c  noop_073 (confirmed) */
{
    /* DC: confirmed genuine no-op (empty function body, no params).
     * Ground-truthed via FUN_8c02245c — correct shape already. */
    (void)s;
}

static void api_074(asb_script_t *s)   /* [ 74] FUN_8c0223f8  push_null_variant (confirmed) */
{
    /* DC: pops 1 int, then calls FUN_8c0dc18a(0, popped) — the exact same
     * call shape as API[76]/`push_null` (FUN_8c022466: `FUN_8c0dc18a(0,
     * param_1)`), whose already-verified-correct implementation is
     * `push_int(0)`. FUN_8c0dc18a only has 1 real parameter, so the "0"
     * is the genuine pushed value and the popped int is discarded — this
     * corrects an earlier, less rigorous reading (todo.md's "growable
     * buffer/queue-id" guess for this cluster): `_DAT_8c2cf048` is just
     * the calling script's own VM stack-top pointer, the same one every
     * push_int call writes through, not a separate mystery queue.
     * Ground-truthed via FUN_8c0223f8 cross-checked against FUN_8c022466. */
    asb_pop_int(s);
    asb_push_int(s, 0);
}

static void api_075(asb_script_t *s)   /* [ 75] FUN_8c022420  push_zero_discard_int (confirmed) */
{
    /* DC: pops 1 int, then calls FUN_8c0dc1a8(0, popped) — same "(0, X)"
     * shape as API[74] above. FUN_8c0dc1a8's single-precision (FPSCR_SZ==0)
     * path pushes only its first argument, i.e. the literal 0, discarding
     * the popped int — same conclusion as API[74]. Ground-truthed via
     * FUN_8c022420/FUN_8c0dc1a8. */
    asb_pop_int(s);
    asb_push_int(s, 0);
}

static void api_076(asb_script_t *s)   /* [ 76] FUN_8c022466  push_null */
{
    asb_push_int(s, 0);
}

static void api_077(asb_script_t *s)   /* [ 77] FUN_8c022480  cos_deg */
{
    /* DC: pops 1 float and forwards to FUN_8c1243b8, which calls the
     * real Dreamcast SDK intrinsic **`r11_libsh4nlfzn_a___in_coss()`**
     * -- unambiguously **cosine** ("libsh4nlfzn" = SH4 non-linear
     * function library; `in_coss` names both the "in"trinsic and the
     * trailing `s` for single-precision cos) -- then checks the
     * result's exponent bits for NaN/Inf (`&0x7f800000==0x7f800000`),
     * writing a diagnostic error code (`0x44c`/`0x44d`) to a fixed
     * global if so, before returning it. Implemented for real using
     * the C library `cosf()`: assumes the popped angle is in
     * **degrees**, matching the one other confirmed script-facing
     * angle convention this project has ground-truthed (`API[175]`/
     * `set_enemy_facing_angle`, which wraps its own angle argument to
     * `0`-`360`) -- not independently re-verified for this specific
     * pair, so a real risk if this call's own convention actually
     * differs (e.g. native SDK radians). Ground-truthed via
     * FUN_8c022480/FUN_8c1243b8. See API[78] below for the matching
     * sine. */
    float deg = asb_pop_float(s);
    asb_push_float(s, cosf(deg * ((float)M_PI / 180.0f)));
}

static void api_078(asb_script_t *s)   /* [ 78] FUN_8c0224b0  sin_deg */
{
    /* DC: pops 1 float and forwards to FUN_8c0224b0's own callee,
     * which calls the real Dreamcast SDK intrinsic
     * **`r11_libsh4nlfzn_a___in_sins()`** -- unambiguously **sine**,
     * the exact sibling of API[77]'s cosine above (same NaN/Inf
     * diagnostic check, same calling shape). Implemented for real
     * using the C library `sinf()`, same degrees assumption as
     * API[77] above -- see that entry's comment for the caveat.
     * Ground-truthed via FUN_8c0224b0/FUN_8c1246f8. */
    float deg = asb_pop_float(s);
    asb_push_float(s, sinf(deg * ((float)M_PI / 180.0f)));
}

static void api_079(asb_script_t *s)   /* [ 79] FUN_8c0224e0  float_transform_0x124170 (tentative) */
{
    /* DC: pop_float -> FUN_8c124170 -> push_float(result), byte-identical
     * control-flow shape to the already-implemented API[77]/[78]
     * (FUN_8c022480/FUN_8c0224b0) — same unresolved sub-call pattern, same
     * 0.0f placeholder choice for consistency. Ground-truthed via
     * FUN_8c0224e0. */
    asb_pop_float(s);
    asb_push_float(s, 0.0f);
}

static void api_080(asb_script_t *s)   /* [ 80] FUN_8c022510  float_transform_0x124210 (tentative) */
{
    /* DC: pop_float -> FUN_8c124210 -> push_float(result), same shape as
     * API[77]/[78]/[79] above. Ground-truthed via FUN_8c022510. */
    asb_pop_float(s);
    asb_push_float(s, 0.0f);
}

static void api_081(asb_script_t *s)   /* [ 81] FUN_8c022540  trigger_animation_transition(object, target_clip) */
{
    /* DC: pops (target_clip, object_ref), calls FUN_8c0204e8(object_ref,
     * target_clip) directly.
     *
     * RELABELLED 2026-08-12 (todo.md (181)). This was "pathfind_object_to_node"
     * over "the confirmed AGD PATH runtime pathfinder", and so was API[515].
     * Both were wrong, and the file already contained the right answer twelve
     * hundred lines away: api_174 calls the very same FUN_8c0204e8 "the
     * animation blend-graph transition helper", which is what it is.
     *
     * FUN_8c0204e8 walks `**(int**)(obj_type_desc + 0x44)` at a 16-byte stride.
     * That is the `.AAD` manifest's `STAT` array -- see api_082 one entry below,
     * the .AAD loader, whose STAT case allocates `count << 4` and fills exactly
     * these fields (flags u16 at +0, count/pointer pairs at +4/+8 and +6/+0xc).
     * STAT is a per-clip adjacency graph, so a "node" is an animation clip and
     * the walk finds a transition route between clips. It has nothing to do
     * with the AGD `PATH` waypoint graph, whose runtime records are 24 bytes
     * with a single link list and which is consumed by API[173] instead.
     *
     * 23 real corpus call sites across 8+ scripts (S14_FA/S21_FA/S26_FA/S31_FA/
     * S36_FA, S36_AP_OUT, LEILA_OFFICE_AS/S22_GS_AS) -- consistent with prop
     * and vehicle animation, which is how those sites read.
     *
     * This port's obj->anim/anim_clip model has no blend graph, so pop the 2
     * values to keep the stack balanced. Ground-truthed via FUN_8c022540. */
    asb_pop_int(s);
    asb_pop_int(s);
}

/* Resolve `<dir><name>.aoa` in the current archive and parse it.  The .AAD
 * sibling of preload_character_clip(): API[82]'s manifest names .aoa clips,
 * where API[242]'s two fixed sets name .aia ones.  Returns 1 if it loaded. */
static int preload_object_clip(const char *dir, const char *name)
{
    char want[256];
    snprintf(want, sizeof(want), "%s%s.aoa", dir ? dir : "", name);
    int wlen = (int)strlen(want);
    const char *found = NULL;
    int n = game_ahf_entry_count();
    for (int i = 0; i < n; i++) {
        const char *pth = game_ahf_entry_path(i);
        if (!pth) continue;
        int plen = (int)strlen(pth);
        if (plen >= wlen && strcasecmp(pth + plen - wlen, want) == 0) { found = pth; break; }
    }
    if (!found) return 0;
    AoaAnim anim;
    memset(&anim, 0, sizeof(anim));
    if (aoa_parse(found, &anim) != 0) return 0;
    aoa_anim_free(&anim);
    return 1;
}

static void api_082(asb_script_t *s)   /* [ 82] FUN_8c022574  load_object_animation_manifest */
{
    /* DC: pops (slot_index, name2_ref, name1_ref, lod_level, object_type),
     * forwards to FUN_8c0209a8 (195 lines). Resolved (was "tentative,
     * exact purpose unknown"): opens "Object\<name2><name1>.aad" -- a
     * newly-identified format, real magic "ASEQ" (own typo'd error string
     * "Error: Not an 'Animation Sequnce'" confirms "Animation SEQuence").
     * See docs/formats.md's new "AAD" section for the full 5-tag spec
     * (ASEQ/NUMA/STAT/EVNT/END_). NUMA lists named .aoa clips, which this
     * function then loads one by one via the confirmed FUN_8c0bcf24 .aoa
     * loader -- i.e. this is the real per-object-type/LOD animation-clip
     * manifest loader, not a generic "LOD subresource". **200 real corpus
     * call sites**. No manifest-driven per-object-type clip discovery
     * exists on this port (aoa_loader.c loads named clips directly by
     * path); pop shape was already correct. Ground-truthed via
     * FUN_8c022574/FUN_8c0209a8.
     *
     * IMPLEMENTED 2026-08-19 (todo.md (261)).  `src/aad_loader.c` now
     * parses the format, and this handler builds the same path the DC
     * builds, resolves it in the mounted archive, and loads every clip
     * the manifest names through the `.aoa` loader API[88] already uses.
     *
     * The argument order was verified at a real call site rather than
     * taken from the comment above, which lists the five values in a
     * different order than the code pops them.  ANGELA_F1.ASB pushes
     * `3, "Jack\\", "Jack", 0, 0` -- so the two refs pop as name1 then
     * name2, and `"Object\\" + name2 + name1 + ".aad"` gives
     * `Object\Jack\Jack.aad`, which exists as OBJECT/JACK/JACK.AAD.  The
     * pop shape itself was already right.
     *
     * Not reproduced: the LOD-variant selection (the DC picks a per-LOD
     * manifest through the object-type descriptor's `+0x4c` array; this
     * port has no object-type descriptor table), and the STAT blend graph
     * -- it is parsed and kept, but nothing here walks it, because this
     * port has no blend-graph transition system.  See API[515]. */
    int   slot  = asb_pop_int(s);
    int   lod   = asb_pop_int(s);
    const char *name1 = asb_pop_str(s);
    const char *name2 = asb_pop_str(s);
    int   type  = asb_pop_int(s);
    (void)slot; (void)lod;

    if (!name1 || !name2) return;

    char want[256];
    snprintf(want, sizeof(want), "Object\\%s%s.aad", name2, name1);
    /* The archive stores paths with backslashes, so a plain suffix match on
     * the built name works -- same lookup API[88] does. */
    int wlen = (int)strlen(want);
    const char *found = NULL;
    int n = game_ahf_entry_count();
    for (int i = 0; i < n; i++) {
        const char *pth = game_ahf_entry_path(i);
        if (!pth) continue;
        int plen = (int)strlen(pth);
        if (plen >= wlen && strcasecmp(pth + plen - wlen, want) == 0) { found = pth; break; }
    }
    if (!found) {
        fprintf(stderr, "[asb] load_object_animation_manifest: '%s' not in current AHF\n", want);
        return;
    }

    if (!game_ahf_find_entry(found)) {
        fprintf(stderr, "[asb] load_object_animation_manifest: cannot open '%s'\n", found);
        return;
    }
    int len = game_ahf_entry_size();
    const unsigned char *data = (const unsigned char *)game_ahf_entry_data();
    AadManifest m;
    /* aad_parse copies out everything it keeps, so the archive's own buffer
     * may be reused by the .aoa loads below. */
    int ok = (data && len > 0) && aad_parse(&m, data, (size_t)len);
    if (!ok) {
        fprintf(stderr, "[asb] load_object_animation_manifest: '%s' failed to parse\n", found);
        return;
    }

    /* Load what the manifest names.  Like API[88] this port has nowhere to
     * keep a per-object-type clip pool, so the parse result is released
     * again -- the value is that a manifest naming a clip that is missing or
     * unparseable says so here, at the moment the script asks for it. */
    int loaded = 0;
    for (int i = 0; i < m.clip_count; i++)
        loaded += preload_object_clip(name2, m.clip_names[i]);

    fprintf(stderr, "[asb] load_object_animation_manifest: type=%d '%s' -- %d clip(s), "
            "%d loaded, %d STAT node(s), %d event list(s)\n",
            type, found, m.clip_count, loaded, m.stat_count, m.event_count);
}

static void api_083(asb_script_t *s)   /* [ 83] FUN_8c0225cc  switch_outfit_variant */
{
    /* Pop order: variant index (pushed second), then the object handle. */
    int variant = asb_pop_int(s);
    int handle  = asb_pop_int(s);
    GameObject *obj = asb_resolve_obj(handle);
    if (!obj) return;

    obj->outfit_variant = variant;
    if (variant == 0) {
        /* Back to the base look: restore whatever state/draw mode was
         * active before switching away from it. */
        obj->state        = obj->saved_state;
        obj->dc_draw_mode = obj->saved_draw_mode;
    } else {
        /* DC (FUN_8c0208ee) forces exactly (obj+0x1e8=5, obj+0x1e5=2) for
         * any non-zero variant. CORRECTED 2026-07-31: that pair is the
         * engine's ordinary non-base-variant setup, not a hide — this used
         * to write render_mode=2 and make the object vanish. */
        obj->saved_state     = obj->state;
        obj->saved_draw_mode = obj->dc_draw_mode;
        obj->state        = 5;
        obj->dc_draw_mode = 2;
    }
}

static void api_084(asb_script_t *s)   /* [ 84] FUN_8c0225fc  set_object_draw_mode -- was mislabeled "set_render_mode" */
{
    /* DC: raw setter for obj+0x1e5, the draw-path selector (see object.h).
     * All 18 corpus call sites push literal 2. CORRECTED 2026-07-31: this
     * wrote this port's render_mode gate, so those 18 sites hid their
     * objects. Ground-truthed via FUN_8c0225fc. */
    int mode   = asb_pop_int(s);
    int handle = asb_pop_int(s);
    GameObject *obj = asb_resolve_obj(handle);
    if (obj) obj->dc_draw_mode = (uint8_t)mode;
}

static void api_085(asb_script_t *s)   /* [ 85] FUN_8c022628  get_object_draw_mode -- was mislabeled "get_render_mode" */
{
    /* Raw getter for obj+0x1e5, the twin of API[84] above.
     * Ground-truthed via FUN_8c022628. */
    int handle = asb_pop_int(s);
    GameObject *obj = asb_resolve_obj(handle);
    asb_push_int(s, obj ? obj->dc_draw_mode : 0);
}

static void api_086(asb_script_t *s)   /* [ 86] FUN_8c022654  set_obj_state (duplicate of API[33]) */
{
    int value  = asb_pop_int(s);
    int handle = asb_pop_int(s);
    GameObject *obj = asb_resolve_obj(handle);
    if (obj) obj->state = (uint8_t)value;
}

static void api_087(asb_script_t *s)   /* [ 87] FUN_8c022680  get_obj_state (duplicate of API[32]) */
{
    int handle = asb_pop_int(s);
    GameObject *obj = asb_resolve_obj(handle);
    asb_push_int(s, obj ? obj->state : 0);
}

static void api_088(asb_script_t *s)   /* [ 88] FUN_8c0228d0  load_object_type_anim */
{
    /* NOT a spawn call, despite the name a previous session guessed from the API
     * table position. Ground truth: FUN_8c0228d0 dispatches on `kind` to one of
     * FUN_8c0bcf24/FUN_8c0bdaac/FUN_8c0bd5f8 — all three are animation-file tag
     * parsers (they build a path "Object\<name2><name1>.<ext>", open it, and bail
     * with "ERROR: {I}Animation file not found!"/"ERROR: In Animation file format!"
     * on failure — not object-spawn logic). The extension picks the container:
     * kind=0 -> .aoa (AOA_, see aoa_parse), kind=1 -> .aia (IANI, aoa_parse_iani),
     * kind=2 -> .ama (a 3rd container format, now partially ground-truthed —
     * see docs/formats.md's "AMA" section: real files are the Sewer_Rat clips,
     * container/tag structure fully mapped, per-track payload only partially
     * decoded — still not supported by aoa_loader.c). The parsed clip is stored
     * into object-type
     * `type`'s clip-slot array at index `slot` (`_DAT_8c24dab8[type]`, offset
     * 0x20/0x40 depending on kind) — i.e. this preloads a named clip into a
     * shared per-object-type template, not into a live instance. The PC port has
     * no object-type-indexed spawn system to hand the cached clip to (spawning
     * here is by AOB path, see objman_create_from_aob/api_368), so there is
     * nothing to store it in yet — this just proves out the real path/parse
     * logic and logs the result. Re-add caching here once type-indexed spawning
     * exists.
     *
     * Argument ORDER corrected 2026-07-29 -- this used to pop the three ints
     * first and crashed the game. Ground truth, DSO_HQ4_WOODENCRATE.ASB
     * instr 17-23 (the S28_30_HQ_4 crash site):
     *
     *     17  PUSH_INT 0          20  PUSH_INT 0
     *     18  ADDR_B 0x18         21  ADDR_B 0x00   -> "FX\"
     *     19  DEREF_INT           22  ADDR_B 0x08   -> "FX_Crate_Blast"
     *                             23  CALL_API 88
     *
     * so the push order is (int, int, int, ref, ref) and the two names are
     * pushed LAST. Popping LIFO therefore yields name2, name1, slot, type,
     * kind. Under the old order the two ADDR_B pointers landed in kind/type
     * and the DEREF_INT value (2) landed in name2, where snprintf's %s
     * dereferenced it: SIGSEGV in libc, reproduced under gdb.
     *
     * Not a one-script quirk: all 44 corpus call sites across 44 scripts
     * have exactly this shape (tools/pop_order_audit.py, which was written
     * for this bug and now checks the whole table).
     *
     * The two strings are a directory prefix and an asset name, in the
     * project's usual two-string resource convention: the FIRST ref pushed
     * is the directory, so it is the SECOND one popped (see api_295 and
     * asb_asset_path(), which concatenates dir then name). Here that is
     * "FX\" + "FX_Crate_Blast" -> FX\FX_Crate_Blast.aoa. */
    const char *name = asb_pop_str(s);
    const char *dir  = asb_pop_str(s);
    int         slot = asb_pop_int(s);
    int         type = asb_pop_int(s);
    int         kind = asb_pop_int(s);

    if (kind == 2) {
        fprintf(stderr, "[asb] load_object_type_anim: type=%d slot=%d kind=.ama "
                "(unsupported container format, skipping)\n", type, slot);
        return;
    }

    char want[256];
    snprintf(want, sizeof(want), "%s%s%s", dir ? dir : "", name ? name : "",
             kind == 1 ? ".aia" : ".aoa");

    const char *found = NULL;
    int n = game_ahf_entry_count();
    int wlen = (int)strlen(want);
    for (int i = 0; i < n; i++) {
        const char *p = game_ahf_entry_path(i);
        if (!p) continue;
        int plen = (int)strlen(p);
        if (plen >= wlen && strcasecmp(p + plen - wlen, want) == 0) { found = p; break; }
    }
    if (!found) {
        fprintf(stderr, "[asb] load_object_type_anim: '%s' not found in current AHF "
                "(type=%d slot=%d)\n", want, type, slot);
        return;
    }

    AoaAnim anim;
    memset(&anim, 0, sizeof(anim));
    int ok = (kind == 1);
    if (ok) {
        AoaClip clip;
        memset(&clip, 0, sizeof(clip));
        ok = (aoa_parse_iani(found, &clip) == 0);
        if (ok) {
            anim.clip_count = 1;
            anim.clips = (AoaClip *)malloc(sizeof(AoaClip));
            if (anim.clips) *anim.clips = clip; else ok = 0;
        }
    } else {
        ok = (aoa_parse(found, &anim) == 0);
    }

    if (!ok) {
        fprintf(stderr, "[asb] load_object_type_anim: failed to parse '%s' "
                "(type=%d slot=%d)\n", found, type, slot);
        return;
    }
    fprintf(stderr, "[asb] load_object_type_anim: type=%d slot=%d <- '%s' (%d clip(s))\n",
            type, slot, found, anim.clip_count);
    aoa_anim_free(&anim);
}

static void api_089(asb_script_t *s)   /* [ 89] FUN_8c022860  set_item_visibility_state (tentative) */
{
    /* DC: pops 3 ints (id, value, mode) and dispatches on `mode`
     * (`0`/`1`/`2`) to one of `FUN_8c099200(value,id,0)`/
     * `FUN_8c0991b0(value,id)`/`FUN_8c099160(value,id)`. Two of these
     * 3 target functions (`FUN_8c099160`/`FUN_8c099200`) are the exact
     * same calls the confirmed AGD `ITEM`-spawn loop
     * (`API[225]`/`load_room_gamedata`'s `FUN_8c0c0d4c`) already
     * makes right after resolving each item's model, gated on whether
     * a named-resource override lookup succeeds -- i.e. this is a
     * real, script-facing entry point into the same item-object
     * visibility/state system. Reads as "set an item's visibility/
     * state to one of 3 modes" -- plausibly tied to the AGD `ITEM`
     * format's own documented "license-gated visibility" byte
     * (`docs/formats.md`'s AGD section). Exact per-mode meaning not
     * individually confirmed. 44 real corpus call sites across 44
     * different scripts (1:1). Ground-truthed via FUN_8c022860/
     * FUN_8c099160/FUN_8c0991b0/FUN_8c099200. No such item-visibility
     * system exists on this port, so pop the 3 values to keep the
     * stack balanced (previous stub already did this correctly --
     * label-only fix). */
    asb_pop_int(s);
    asb_pop_int(s);
    asb_pop_int(s);
}

static void api_090(asb_script_t *s)   /* [ 90] FUN_8c0226ac  registry_manager_query(mode, value) -> result (tentative) */
{
    /* DC: pops 2 ints (mode, value); mode==0 forwards to FUN_8c08d59c,
     * else FUN_8c08d648 — both via the shared manager handle
     * `_DAT_8c20cd44` (todo.md's "Deep re-pass 5" cluster, manager
     * identity not resolved: candidates are inventory/HUD-widget/
     * particle-system) — and pushes 1 int result either way. Ground-
     * truthed via FUN_8c0226ac. That manager isn't modeled on this port,
     * so pop the 2 values and push a 0 sentinel instead of leaving the
     * stack unbalanced (previous stub did neither — same bug class as
     * API[397] etc.). */
    asb_pop_int(s);
    asb_pop_int(s);
    asb_push_int(s, 0);
}

static void api_091(asb_script_t *s)   /* [ 91] FUN_8c022714  registry_manager_command(mode, a, b) (tentative) */
{
    /* DC: pops 3 ints (mode, a, b); mode==0 forwards (manager, b) to
     * FUN_8c08d496, else forwards (manager, b, a) to FUN_8c08d3f4 — same
     * `_DAT_8c20cd44` manager cluster as API[90], no return value.
     * Ground-truthed via FUN_8c022714. Pop the 3 values to keep the
     * stack balanced (previous stub popped nothing — same bug class as
     * API[397] etc.). */
    asb_pop_int(s);
    asb_pop_int(s);
    asb_pop_int(s);
}

static void api_092(asb_script_t *s)   /* [ 92] FUN_8c022770  is_registry_item_active (tentative) */
{
    /* DC: pops 1 int (item id), forwards it to FUN_8c08d910(_DAT_8c20cd44,
     * id, id), pushes the bool result. FUN_8c08d910 walks the same
     * hierarchical name->value registry this project already ground-
     * truthed for the virtual-key/analog-input mapping (32-byte nodes,
     * FUN_8c08d3f4=add/FUN_8c08d496=remove/FUN_8c08d890=float-lookup),
     * matching a node whose +4 id field equals the popped int AND whose
     * +0xc "enabled" flag is non-zero. New finding: on a match it also
     * has a side effect, DAT_8c151d34 = DAT_8c147b30 — stamping some
     * other timer/state to the value of the already-documented AFK/
     * idle-timer global (DAT_8c147b30, see the api_* comment near line
     * ~10266) — plausibly "record last-active-input timestamp". Given
     * the shared registry's known re-use for virtual-button state, this
     * reads as a generic "is virtual key/registry item N active" bool
     * query (25 corpus calls across 11 scripts, incl. 5060HZ.ASB display-
     * settings and 6 level *_FA scripts). Push a 0 sentinel — this port
     * has no equivalent registry-driven virtual-key active state. */
    asb_pop_int(s);
    asb_push_int(s, 0);
}

static void api_093(asb_script_t *s)   /* [ 93] FUN_8c0227ac  get_setting_value_by_id(id) -> value (tentative) */
{
    /* DC: pops 1 int (an id), forwards it to FUN_8c08d890 — walks a
     * linked list (up to `*(_DAT_8c20cd44+8)` entries, `+0x1c` next-
     * pointer) starting at `*(_DAT_8c20cd44+0xc)` for the entry whose
     * own `+4` field matches the popped id, and returns a float from
     * that entry's `+8` field (with a side effect: if nonzero, snapshots
     * a global `DAT_8c151d34 = DAT_8c147b30`). `FUN_8c0dc1a8` (the
     * "push" call here) was already confirmed elsewhere in this file
     * (see API[74]/[75]'s comments) to just be this project's normal
     * VM-stack push — no separate queue involved. Only real corpus
     * caller is `5060HZ.ASB`, this project's confirmed display/refresh-
     * rate settings screen — reads as "look up a named setting's
     * current value by id", plausibly a settings-menu-item getter. The
     * single-precision branch discards the computed value and
     * substitutes an unrelated register — an ambiguous FPU-pairing
     * pattern, same class as API[77]-[80]/[151], where a 0.0f
     * placeholder was already chosen for consistency. Ground-truthed
     * via FUN_8c0227ac/FUN_8c08d890. Pop the value and push 0.0f
     * (previous stub already did this correctly — label-only fix). */
    asb_pop_int(s);
    asb_push_float(s, 0.0f);
}

static void api_094(asb_script_t *s)   /* [ 94] FUN_8c022970  reload_ahf_archive(path) -- was "vtable_cleanup_dispatch" */
{
    /* CORRECTED 2026-07-31, and this one was never a vtable. The old
     * reading ("a generic 4-stage function-pointer/vtable dispatch
     * chain", "the indirect targets aren't statically resolved so
     * there's nothing concrete to port") came entirely from Ghidra not
     * following five literal-pool loads. They are ordinary constants in
     * the file; reading them out of 1ST_READ.BIN resolves all five:
     *
     *     0x8c0229b0 -> 8c0dc162   the VM's pop_ref helper
     *     0x8c0229b4 -> 8c14b644   a global gate flag
     *     0x8c0229b8 -> 8c019370   unload the current archive
     *     0x8c0229bc -> 8c1247e8   strlen
     *     0x8c0229c0 -> 8c019148   load an AHF archive
     *
     * So the function reads, in full:
     *
     *     path = pop_ref(script);
     *     if (*(int *)0x8c14b644 == 1) {
     *         unload_current_archive();          // FUN_8c019370
     *         if (strlen(path) != 0)
     *             load_ahf_archive(path);        // FUN_8c019148
     *     }
     *
     * `FUN_8c019148` is not a guess: API[229]'s level-change writeup
     * already ground-truthed it as the archive loader (it strcpys the
     * path to 0x8c189aec and opens it), and `FUN_8c019370` is its
     * matching teardown -- both gate on the same `DAT_8c147b6c`. The
     * flag at 0x8c14b644 is also touched by `FUN_8c0954b4`, API[229]'s
     * own consumer, so API[94] is the *direct* form of the archive swap
     * that API[229] reaches indirectly via a pending-name buffer.
     *
     * **Behavioural fix, not just a label.** The DC pops a ref; this
     * stub popped nothing, so it left an operand stranded on the VM
     * stack -- the same bug class as API[397]. Now popped.
     *
     * Corpus: exactly 1 site, `HEADHUNTER.ASB` instruction 4 -- the
     * fifth instruction of the game's root script -- passing
     * `AHFDATA\HeadHunter.AHF`, the main archive. That is the game
     * mounting its own data at boot.
     *
     * Worth recording as a near-miss: this argument was flagged by
     * `tools/api_string_args.py` as a possible over-collection (the
     * documented API[559] limit), because the decompiled function
     * appeared to pop nothing. It was a true positive -- the *decompiler*
     * was wrong, not the tool. When those two disagree, resolve the
     * pointers before believing either.
     *
     * The answer was next door the whole time. **API[95]** below --
     * FUN_8c0229c4, the very next function in the ROM and the very next
     * dispatch entry -- was already ground-truthed as `swap_ahf_archive`
     * and is one of the few APIs this port really implements. It calls
     * the same FUN_8c019370 + FUN_8c019148 pair, gates on the same
     * DAT_8c14b644, and carries the verbatim error string
     * "Failed to open AHFFile". API[94] is its non-restoring form: mount
     * this archive, no save/restore bracket.
     *
     * Not wired, and not for lack of a means -- `game_ahf_swap_to()` is
     * already exported and called from api_095 just below. The reason is
     * semantic: API[94] mounts permanently with no restore, and on this
     * port the archive lifecycle is driven by ahf_manager/game_main, not
     * by scripts. Mounting HeadHunter.AHF over the level archive from a
     * single boot-time call site would fight that, so the pop is the
     * honest stopping point. */
    asb_pop_ref(s);             /* archive path, e.g. "AHFDATA\HeadHunter.AHF" */
}

static void api_095(asb_script_t *s)   /* [ 95] swap_ahf_archive(mode, name_ref) -- was mislabeled "set_npc_path" */
{
    /* NOT set_npc_path -- ground-truthed via FUN_8c0229c4's actual body:
     * mode==0 closes the current archive and reopens the one saved by a
     * prior mode!=0 call (restoring `DAT_8c147c58`, cleared after);
     * mode!=0 hard-errors if a swap is already pending
     * ("Previous AHFSecondFile call has not been closed"), otherwise
     * remembers the current archive and opens a *named* one via the
     * literal DC format string `"AHFDATA\%s%s"` + `".AHF"` -- the script
     * passes the full base name directly (e.g. `"S14_FA"`), not a
     * computed suffix. Real scripts use this to briefly swap into an
     * area's asset-supplement archive (props/vehicles not bundled in
     * the main level archive, e.g. FactoryArea's missing trees/cars
     * live in S14_FA.AHF/S21_FA.AHF/etc.), spawn from it, then swap
     * back. Implemented for real via game_ahf_swap_to()/
     * game_ahf_swap_restore() (src/ahf_manager.c) rather than left as a
     * stack-shape-only stub, since this directly fixes missing-asset
     * gaps in level scenes. Ground-truthed via FUN_8c0229c4. */
    int mode = asb_pop_int(s);
    const char *name = asb_pop_str(s);
    if (mode == 0) {
        game_ahf_swap_restore();
    } else {
        game_ahf_swap_to(name);
    }
}

static void api_096(asb_script_t *s)   /* [ 96] FUN_8c022abe  push_engine_state_context (NOT update_game) */
{
    /* DC: takes no VM operand at all (param_1 is the implicit self-script
     * pointer, forwarded straight into FUN_8c09baec — no FUN_8c0dc150/
     * 162/178 pop call anywhere). Ground-truthed via FUN_8c022abe/
     * FUN_8c09baec: allocates a 0x48-byte record, copies ~18 core
     * engine-state globals into it, and pushes it onto an internal
     * linked C-level stack (DAT_8c151440) — a nested context/state-scope
     * push, plausibly how the engine cleanly enters a scoped memory/state
     * region (a minigame, a nested menu, a cutscene overlay). This is
     * *not* the ASB VM's script value stack, so there's genuinely nothing
     * to pop/push here — correct empty shape already. The previous
     * "update_game" label was an unverified guess from an earlier, less
     * rigorous pass; corrected per the ground-truthed finding. */
    (void)s;
}

static void api_097(asb_script_t *s)   /* [ 97] FUN_8c022af0  pop_engine_state_context */
{
    /* DC: the exact inverse of API[96] above — pops the internal
     * DAT_8c151440 context stack, restores all ~18 globals from the
     * popped snapshot, and frees the record back to the memory pool.
     * Ground-truthed via FUN_8c022af0/FUN_8c09bbfc. Also takes no VM
     * operand at all — correct empty shape already. */
    (void)s;
}

static void api_098(asb_script_t *s)   /* [ 98] FUN_8c022b14  crowd_system_query(a, b) -> result (tentative) */
{
    /* DC: pops 2 ints, forwards them to FUN_8c0a28e4 — part of the
     * string-confirmed background-pedestrian/crowd system (APIs
     * 98-102). Pushes 1 int result. Ground-truthed via FUN_8c022b14.
     * No pedestrian/crowd system exists on this port, so pop the 2
     * values and push a 0 sentinel (previous stub did neither — same
     * bug class as API[397] etc.). */
    asb_pop_int(s);
    asb_pop_int(s);
    asb_push_int(s, 0);
}

static void api_099(asb_script_t *s)   /* [ 99] FUN_8c022b50  crowd_system_set_param(x, y, id) (tentative) */
{
    /* DC: pops 2 floats + 1 int, forwards them to FUN_8c0a29e4 (same
     * pedestrian/crowd system as API[98] above), no return value.
     * Ground-truthed via FUN_8c022b50. Pop the correct shape (previous
     * stub popped nothing — same bug class as API[397] etc.). */
    asb_pop_float(s);
    asb_pop_float(s);
    asb_pop_int(s);
}

static void api_100(asb_script_t *s)   /* [100] FUN_8c022b94  crowd_system_command(a, b) (tentative) */
{
    /* DC: pops 2 ints, forwards them to FUN_8c0a2ddc (same pedestrian/
     * crowd system as API[98] above), no return value. Ground-truthed
     * via FUN_8c022b94. Pop the 2 values (previous stub popped nothing
     * — same bug class as API[397] etc.). */
    asb_pop_int(s);
    asb_pop_int(s);
}

static void api_101(asb_script_t *s)   /* [101] FUN_8c022bc4  crowd_system_query4(a, b, c, d) -> result (tentative) */
{
    /* DC: pops 4 ints, forwards them to FUN_8c0a2dc4 (same pedestrian/
     * crowd system as API[98] above), pushes 1 int result. Ground-
     * truthed via FUN_8c022bc4. Pop the 4 values and push a 0 sentinel
     * (previous stub did neither — same bug class as API[397] etc.). */
    asb_pop_int(s);
    asb_pop_int(s);
    asb_pop_int(s);
    asb_pop_int(s);
    asb_push_int(s, 0);
}

static void api_102(asb_script_t *s)   /* [102] FUN_8c022c14  crowd_system_command1(a) (tentative) */
{
    /* DC: pops 1 int, forwards it to FUN_8c0a2bf8 (same pedestrian/
     * crowd system as API[98] above), no return value. Ground-truthed
     * via FUN_8c022c14. Pop the value (previous stub popped nothing —
     * same bug class as API[397] etc.). */
    asb_pop_int(s);
}

static void api_103(asb_script_t *s)   /* [103] init_pedestrian_crowd(count, scale) — FUN_8c0230b4 -> FUN_8c03a368 */
{
    /* DC: pops 2 ints, forwards them to FUN_8c03a368 — sits immediately
     * after `API[98]`-`[102]`'s already fully ground-truthed pedestrian-
     * path/type-registration system (todo.md's "background-pedestrian/
     * crowd system" find, `s_Too_many_pedestrian_types` etc.), and turns
     * out to be its missing **crowd-population/spawn call**: gated on a
     * master enable flag (`DAT_8c151d14`), it builds a weighted-random
     * selection table over the (max 17) registered pedestrian types by
     * checking which are actually loaded in the confirmed object-type
     * table (`_DAT_8c24dab8`), scans each loaded type's sub-objects for
     * the most common "state==4" variant, then spawns the requested
     * count of NPCs via the confirmed lightweight-spawn call
     * (`FUN_8c0992fc`, the same one used for rats/spiders) into a
     * `0x128`-byte-stride tracking array, placed along the registered
     * pedestrian path(s). One popped value is the spawn count
     * (`_DAT_8c2070c0`), the other a spacing/scale factor (multiplied by
     * 100 before use). No return value. Ground-truthed via FUN_8c0230b4
     * -> FUN_8c03a368 -> FUN_8c0992fc/FUN_8c0b6cc4/FUN_8c098d44. No such
     * crowd system exists on this port, so pop the correct count
     * (previous stub popped nothing — same bug class as API[397] etc.). */
    asb_pop_int(s); asb_pop_int(s);
}

/* The traffic-vehicle catalog -- API[104] registers into it, API[105] reads
 * handles back out, and API[106] sets each slot's spawn weight.
 *
 * DC shape: one 0x34-byte-stride record per slot at 0x8c148928, 17 entries;
 * the object-TYPE handle sits at +0x10 (which is why the address 0x8c148938
 * appears throughout the older comments -- it is base + 0x10, not the base).
 * Ground truth for the slot map is the corpus itself: all 156 API[104] call
 * sites pass dir "Cars\", and every script that registers a given slot
 * registers the same vehicle in it.  13 of the 17 slots are used; 0, 10, 14
 * and 15 are never registered by any script.
 *
 * Argument order was taken from a real call site rather than from the comment
 * text: S14_FA.ASB pushes `8, "Cars\", "Bigfoot"`, so the pops are name, dir,
 * slot -- and slot 8 is Bigfoot, matching the documented map exactly.
 *
 * HANDLE CONVENTION: `slot + 1`, so 0 keeps meaning "no handle", the same way
 * every other pool in this file numbers its entries.  The DC's handle is an
 * opaque object-type pointer; nothing here can reproduce that, and every
 * consumer of the handle (API[51], [54], [55], [152]) is still a stub, so the
 * convention is chosen to be useful rather than bit-compatible.  It is stated
 * here because a later pass wiring those consumers has to agree with it. */
#define ASB_VEHICLE_SLOTS 17

typedef struct {
    char  dir[64];
    char  name[64];
    char  ahf[256];   /* archive path, empty when the model is not in the mount */
    float weight;     /* API[106]'s per-type spawn weight */
    int   registered;
} AsbVehicleType;

static AsbVehicleType g_vehicle_types[ASB_VEHICLE_SLOTS];

/* Same lifetime as the named-resource pool: flushed per level script reload,
 * NOT per archive -- the port mounts HERO/ENEMIES inside a level's own setup
 * and swaps back, so an archive-keyed flush would invalidate handles the
 * level's scripts still hold.  That mistake is documented at
 * asb_named_res_register(); this table must not repeat it. */
void asb_vehicle_types_reset(void)
{
    memset(g_vehicle_types, 0, sizeof(g_vehicle_types));
}

/* Archive path for a vehicle handle, or NULL. The eventual spawner needs this;
 * exposing it now keeps API[105]'s handle meaningful rather than a bare int. */
const char *asb_vehicle_ahf(int handle)
{
    if (handle <= 0 || handle > ASB_VEHICLE_SLOTS) return NULL;
    const AsbVehicleType *v = &g_vehicle_types[handle - 1];
    return (v->registered && v->ahf[0]) ? v->ahf : NULL;
}

const char *asb_vehicle_name(int handle)
{
    if (handle <= 0 || handle > ASB_VEHICLE_SLOTS) return NULL;
    const AsbVehicleType *v = &g_vehicle_types[handle - 1];
    return v->registered ? v->name : NULL;
}

static void api_104(asb_script_t *s)   /* [104] FUN_8c0230e4  register_named_resource */
{
    /* DC: pops (dir_ref, name_ref, slot_index), resolves the named
     * resource via the already-known FUN_8c0a1914(dir,name), and stores
     * the result plus a value into two parallel 0x34-byte-stride tables
     * (DAT_8c148938/DAT_8c148928) indexed by slot_index. CORRECTED
     * (this doc's own candidate-guessing here was superseded, not just
     * unconfirmed): this is the confirmed pedestrian-type registration
     * table `API[103]`/`init_pedestrian_crowd` and `API[106]`/
     * `set_pedestrian_type_weight` above also operate on -- not a
     * camera-path/subtitle/trigger table as this comment originally
     * speculated, since the earlier pass wrote this before `API[103]`
     * had been traced to its consumer. `DAT_8c148938` holds the
     * resolved type/object handle per slot; the 2nd write here
     * (previously called a "loaded flag") is really the low word of
     * the per-type spawn-weight double `API[106]` sets the rest of.
     * Ground-truthed via FUN_8c0230e4 (todo.md's "Deep re-pass 6"
     * find). Those tables aren't modeled on this port, so pop the 3
     * values to keep the stack balanced (previous stub popped nothing
     * — same bug class as API[397] etc.).
     *
     * **RESOLVED 2026-07-31 (todo.md entry 21): this is the TRAFFIC-
     * VEHICLE catalog, not a pedestrian table.** Resolving the operands
     * of all 156 `API[104]` call sites in the corpus: **every single one
     * passes dir = "Cars\"**, and the slot -> name map is globally
     * consistent -- every script that registers a given slot registers
     * the same vehicle in it:
     *
     *   1 DodgeVan     2,3,4,5 Honda (4 variants)   6 Cadillac
     *   7 ChevyPickup  8 Bigfoot     9 DodgePickup  11 Volvo
     *   12 Audi        13 Chevrolet  16 MitsubishiJeep
     *
     * 13 of the 17 slots are used; 0, 10, 14 and 15 are never
     * registered by any script. Each model also has a `_low` LOD twin
     * in the same string tables. Every user is a mode-6 (motorbike /
     * outdoor) level -- see API[224]/API[242].
     *
     * Gotcha that cost two wrong conclusions in a row, worth stating:
     * `ADDR_B <n>` pushes `frame_b + n` and **frame_b is the data2
     * pointer**, so the operand is a direct offset into the string
     * section. `inspect_asb.py`'s header listing prints string offsets
     * with `data1_size` already added, so comparing a raw ADDR_B
     * operand against that listing shifts every lookup by 212 bytes and
     * silently resolves to a neighbouring string.
     *
     * IMPLEMENTED 2026-08-19 (todo.md (262)).  "Those tables aren't
     * modeled on this port" is retracted -- g_vehicle_types above is that
     * table.  The pop order was re-checked at a real call site
     * (S14_FA.ASB: `8, "Cars\\", "Bigfoot"`) rather than read off the
     * comment, so name pops first, then dir, then the slot. */
    const char *name = asb_pop_str(s);
    const char *dir  = asb_pop_str(s);
    int         slot = asb_pop_int(s);

    if (slot < 0 || slot >= ASB_VEHICLE_SLOTS) {
        fprintf(stderr, "[asb] register_named_resource: slot %d out of range\n", slot);
        return;
    }
    AsbVehicleType *v = &g_vehicle_types[slot];
    snprintf(v->dir,  sizeof(v->dir),  "%s", dir  ? dir  : "");
    snprintf(v->name, sizeof(v->name), "%s", name ? name : "");
    asb_named_res_ahf_build(v->dir, v->name, v->ahf, sizeof(v->ahf));
    v->registered = 1;

    fprintf(stderr, "[asb] vehicle[%d] = '%s%s'%s\n", slot, v->dir, v->name,
            v->ahf[0] ? "" : "  (not in the mounted archive)");
}

static void api_105(asb_script_t *s)   /* [105] FUN_8c02316c  get_object_type_handle(type_idx) -> handle -- was "get_pedestrian_type_field_0", before that "get_obj_flag" */
{
    /* RENAMED 2026-08-15 (todo.md (237)): the corpus shows it is a
     * SELECTOR, not a pedestrian-specific getter. The traffic setup
     * idiom calls it once before each configuration call and the
     * returned handle is that call's missing operand:
     *
     *   h = API[105](8);            API[54](h, 2, 50f)
     *   h = API[105](8);            API[55]("Cars\","Bigfoot_low", h, 150f)
     *   h = API[105](8);            API[152](h, 0f, 5f, -20f, 100f)
     *   h = API[105](8);            API[51](h)
     *
     * That also explains why a naive operand walk-back reports API[54]
     * as "(2, 50f)" and API[55] as "(150f)": the handle push sits on
     * the far side of the intervening CALL_API. */
    /* 2026-07-24, corpus-usage ranking (480 real call sites -- the 3rd
     * highest of all 619 APIs): NOT a generic per-object flag getter.
     * FUN_8c02316c pops 1 int (index) and reads/pushes the u32 field at
     * offset 0 of `&DAT_8c148938 + index*0x34` -- the exact same
     * `0x34`-byte-stride pedestrian-type table `API[104]`/
     * `register_named_resource` and `API[106]`/
     * `set_pedestrian_type_weight` already operate on (see API[106]'s
     * comment for the full table writeup). A pure field getter, no
     * side effects. "get_obj_flag" was never ground-truthed -- an
     * unverified guess from the name alone. Ground-truthed via
     * FUN_8c02316c. No pedestrian-crowd system exists on this port
     * (same as API[104]/[106]), so the existing pop/push shape was
     * already correct -- label-only fix.
     *
     * **Corrected 2026-07-31 (todo.md entry 20)**: `&DAT_8c148938` is
     * base + 0x10, not the base (real base 0x8c148928, 17 entries), and
     * the field this pushes is that record's object-TYPE handle. The
     * table is the **traffic-vehicle catalog**, not a pedestrian one --
     * all 156 API[104] registrations pass dir="Cars\" with a globally
     * consistent slot -> vehicle map (todo.md entry 21). So this getter
     * fetches a car model's loaded type handle; the dominant idiom
     * `API[51](API[105](i))` flags every surface of that car model.
     *
     * IMPLEMENTED 2026-08-19 (todo.md (262)).  Returns `slot + 1` for a
     * registered slot and 0 otherwise -- see the handle-convention note on
     * g_vehicle_types.  Previously this pushed a hardcoded 0, i.e. "no
     * handle", at all 580 of its call sites, which made every
     * configuration call that takes the handle a no-op regardless of
     * whether that call was implemented. */
    int slot = asb_pop_int(s);
    if (slot < 0 || slot >= ASB_VEHICLE_SLOTS || !g_vehicle_types[slot].registered) {
        asb_push_int(s, 0);
        return;
    }
    asb_push_int(s, slot + 1);
}

static void api_106(asb_script_t *s)   /* [106] FUN_8c0231a0  set_traffic_type_weight(type_idx, 1, weight) */
{
    /* CONFIRMED FROM THE CORPUS 2026-08-15 (todo.md (237),
     * tools/api_num_args.py): 140 call sites, ZERO with a computed
     * operand, always exactly three literals. push1 takes ten distinct
     * values -- 1, 2, 6, 7, 8, 9, 11, 12, 13, 16 -- each exactly 14
     * times, i.e. the same fourteen scripts each register the same ten
     * type slots out of a 17-slot space. push2 is always 1. push3 is
     * 1.0f at 126 sites and 0.1f at 14 -- and the 0.1f is index 8 in
     * ALL FOURTEEN scripts.
     *
     * And the "pedestrians" are CARS: API[104] resolves every one of
     * its 192 corpus arguments under the prefix "Cars\" --
     * DodgeVan(1), Honda(2,3,4,5), Cadillac(6), ChevyPickup(7),
     * Bigfoot(8), DodgePickup(9), Volvo(11), Audi(12), Chevrolet(13),
     * MitsubishiJeep(16). So this is the background TRAFFIC mix, and
     * the one type the game makes ten times rarer everywhere is the
     * Bigfoot monster truck. */
    /* DC: pops (float, int, int), forwards to FUN_8c03a28a -- now
     * traced (was "untraced" in an earlier pass). It writes into the
     * SAME `0x34`-byte-stride pedestrian-type table `API[104]`/
     * `register_named_resource` above already touches (`&DAT_8c148938`
     * -- confirmed the exact table `API[103]`/`init_pedestrian_crowd`
     * reads from directly: `DAT_8c148928`/`DAT_8c14892c` (this API's
     * write target) are read there as an adjacent-field double used in
     * the crowd spawner's own weighted-random type-selection math, and
     * `DAT_8c148928 != 0` gates whether a type is eligible to spawn at
     * all -- i.e. **`API[104]`'s "loaded flag" characterization was an
     * approximation**: `DAT_8c148928`/`_2c` together are really a
     * per-type spawn-weight double, and the "!=0" checks elsewhere are
     * just testing whether that weight was ever set, not a separate
     * boolean. Gated on the target type actually being loaded
     * (`_DAT_8c24dab8`-table check), only writing the weight if so.
     * **120 real corpus call sites concentrated in only 12 scripts**
     * (~10 hits/script), consistent with a level's crowd-setup script
     * configuring the spawn weight for each of several pedestrian
     * types in a loop. Ground-truthed via FUN_8c0231a0/FUN_8c03a28a/
     * FUN_8c03a368 (cross-referencing `API[103]`'s own consumer code).
     * No such crowd system exists on this port, so pop the 3 values to
     * keep the stack balanced (previous stub already did this
     * correctly -- label-only fix).
     *
     * **CORRECTED 2026-07-31 (todo.md entry 20)** -- three things about
     * this table, which API[104]/[105]/[106]/[103] comments all share:
     *
     * 1. **`0x8c148938` is not the base, it is base + 0x10.** This
     *    function writes `&DAT_8c148928 + i*0x34` and `&DAT_8c14892c +
     *    i*0x34`, both below it, and FUN_8c03a31c resets `DAT_8c148928`
     *    and `DAT_8c148938` together. Real base: **0x8c148928**.
     * 2. **The table has exactly 17 entries** -- FUN_8c03a31c's reset
     *    loop runs `local_4 < 0x11`. Per-record: +0x00/+0x04 the weight
     *    double (this API's write target), +0x10 the object-TYPE handle
     *    (what API[105] pushes), +0x14 a variant counter that is 0
     *    everywhere except entries 1..4 which read 0,1,2,3, and
     *    +0x18/+0x1c/+0x20 three floats static in the ROM.
     * 3. **"Pedestrian" is wrong: this is the TRAFFIC-VEHICLE catalog.**
     *    All 156 API[104] registrations in the corpus pass dir="Cars\",
     *    with a globally consistent slot -> vehicle map (see API[104]).
     *    So API[103]'s weighted-random selection is picking which car
     *    model to spawn into traffic, and this API sets that model's
     *    spawn weight. Every user is a mode-6 (motorbike) level.
     *
     *    Two earlier readings of this table were both wrong and are
     *    retracted: "pedestrian type" (never evidenced), and my own
     *    intermediate "not a vehicle catalog either, because slots 7
     *    and 11 register 'S14_AP_OUT' and 'TimeFont'" -- that came from
     *    misresolving ADDR_B operands against inspect_asb.py's listing,
     *    which prints string offsets with data1_size added. See
     *    API[104]'s comment for the exact gotcha.
     *
     *    Still NOT established: the three floats at +0x18/+0x1c/+0x20.
     *    They are car-sized triples (353x141x110 = 1:0.40:0.31 against a
     *    real car's 1:0.40:0.32, height smallest in every row), but they
     *    do not line up with the proven slot map -- slot 16
     *    (MitsubishiJeep, definitely registered) reads 0/0/1 while slots
     *    0/10/14/15, which no script ever registers, carry full
     *    dimensions. A -1 shift makes it fit perfectly (Honda's slots
     *    2..5 would all read 319x115.5x82 with +0x14 counting 0,1,2,3),
     *    but nothing in the code justifies that shift, so these are
     *    probably an adjacent 16-entry array rather than fields of this
     *    0x34 record. Do not treat them as per-slot dimensions. */
    asb_pop_float(s);
    asb_pop_int(s); asb_pop_int(s);
}

static void api_107(asb_script_t *s)   /* [107] FUN_8c0231e0  bind_named_light_to_whole_crowd -- was mislabeled "set_crowd_path" */
{
    /* CORRECTED 2026-07-31. The previous writeup traced the call chain
     * correctly and then misidentified the table at the end of it. It
     * called `DAT_8c151cb4`/`0x8c26edc8` "a SEPARATE named-path table"
     * and read `+0x1b0` as "the NPC's movement-pointer field". It is
     * neither: that is the **named-light table**, and API[24] one page
     * up already documents it byte-for-byte -- same count global, same
     * `0x7c` stride, same base, same name at `+0x70`, same
     * case-insensitive compare `FUN_8c0dd3a4`, same writes
     * (`+0x1c4`=1.0 blend weight, `+0x1c8`/`+0x1cc`=the float,
     * `+0x1b0`=&record). Not a similar function: FUN_8c03ab34 calls
     * **FUN_8c0c69dc**, the very function API[24] calls. The only
     * difference is the loop around it.
     *
     * So API[107] is the bulk form of API[24]: it walks every entry of
     * the pedestrian-crowd live-NPC table (`_DAT_8c2070c0` count,
     * `0x128` stride @ `0x8c20599c`, the table API[103] documents) and
     * binds all of them to one named light in a single call.
     *
     * The corpus is what caught it. All 12 arguments at all 12 call
     * sites (12 scripts) are `Sunlight` (10) and `SunLight` (2) -- the
     * same vocabulary API[24] passes 308 times, and not one path name
     * anywhere. Nothing reroutes pedestrians onto a path called
     * "Sunlight". Resolved via tools/api_string_args.py.
     *
     * Also settles the float the old comment gave up on: it is not a
     * speed, it is API[24]'s intensity/blend value, landing in the same
     * `+0x1c8`/`+0x1cc` pair. Ground-truthed via
     * FUN_8c0231e0/FUN_8c03ab34/FUN_8c0c69dc.
     *
     * Not implemented, for API[24]'s reason: this port has one global
     * directional light in kamui2.c and no per-object light binding.
     * Popping the 2 values keeps the stack balanced. */
    asb_pop_float(s);           /* intensity/blend -> npc+0x1c8 / +0x1cc */
    asb_pop_ref(s);             /* light name, matched against +0x70    */
}

static void api_108(asb_script_t *s)   /* [108] FUN_8c023214  spawn_skillpoint_hud_counter */
{
    /* DC: takes no VM operand — forwards the calling script's own
     * pointer straight into FUN_8c049270, which cross-confirms the
     * already-documented HUD skill-point-counter spawn finding (no new
     * info): resolves and spawns the confirmed literal-named widgets
     * "counter_skillpoint"/"counter_skillpoint_back" (both verbatim
     * strings recovered from 1ST_READ.BIN's rodata). 17 real corpus call
     * sites, 17 different scripts (1 per script — a one-time per-level
     * spawn). Ground-truthed via FUN_8c023214/FUN_8c049270. Correct
     * empty shape already (header name added for consistency, no
     * behavior change). */
    (void)s;
}

static void api_109(asb_script_t *s)   /* [109] FUN_8c023228  get_env_value */
{
    asb_push_int(s, 0);
}

static void api_110(asb_script_t *s)   /* [110] FUN_8c022c3c  create_rigid_body_definition */
{
    /* DC: forwards to FUN_8c0c8bf8 -- a real, if lightweight, rigid-body
     * physics engine with genuine DC source names recovered this
     * session ("Simulation.h"/"Too many rigid body definitions"/
     * "Too many bounding vertices added to rigid body definition"):
     * up to 6 shared, reusable rigid-body shape "definitions" (each
     * holding a vertex-count-sized bounding-vertex array), consumed by
     * up to 50 concurrent per-object simulation "worlds" (see
     * FUN_8c0a3d48/DAT_8c151d54). This is the SAME system already
     * documented in todo.md's "Object <-> object (grenades...)" row as
     * a "generic 10-channel mover object" -- DAT_8c151d54 is the
     * identical global, just previously under-described; grenade
     * flight specifically pushes only 2 keyframes into it (a straight
     * line through the physics world), the underlying engine itself is
     * more general. Exact per-argument roles not individually
     * re-derived (Ghidra's hidden-FPU-register-args ambiguity applies
     * here too, same as elsewhere in this codebase) -- pop shape left
     * unchanged (already correct), label/comment only. No rigid-body/
     * physics-world system exists on this port.
     *
     * IMPLEMENTED 2026-08-20 (todo.md (277)) in src/rigid_body.c -- the
     * sentence above is retracted, a definition pool now exists. Which of
     * the two floats is param_1 (record +0x00) and which is param_2
     * (+0x04) is still unresolved: both are stored, neither is consumed. */
    int32_t arg4  = asb_pop_int(s);
    int32_t vcap  = asb_pop_int(s);
    float   f_b   = asb_pop_float(s);
    float   f_a   = asb_pop_float(s);
    asb_push_int(s, rb_def_create(f_a, f_b, vcap, arg4));
}

static void api_111(asb_script_t *s)   /* [111] FUN_8c022c98  set_rigid_body_scale */
{
    /* DC: pops (x,y,z,definition_handle), forwards to FUN_8c0c8e56, which
     * writes struct offsets +0x14/+0x18/+0x1c on the same 0x50-byte-
     * stride rigid-body-definition record API[110]/create_rigid_body_
     * definition allocates (see that API's comment) -- those exact
     * offsets default to (1.0,1.0,1.0) at creation time (confirmed by
     * directly reading FUN_8c0c8bf8), i.e. a real per-axis scale
     * vector. Ground-truthed via FUN_8c022c98/FUN_8c0c8e56. No
     * rigid-body system exists on this port; pop shape was already
     * correct.
     *
     * IMPLEMENTED 2026-08-20 (todo.md (277)) in src/rigid_body.c -- the
     * sentence above is retracted. API[123] overwrites this same triple
     * from the accumulated bounding vertices, so whichever of the two
     * runs last wins. */
    float   z   = asb_pop_float(s);
    float   y   = asb_pop_float(s);
    float   x   = asb_pop_float(s);
    int32_t def = asb_pop_int(s);
    rb_def_set_prop14(def, x, y, z);
}

static void api_112(asb_script_t *s)   /* [112] FUN_8c022ce8  set_rigid_body_vec_field_0x20 */
{
    /* DC: pops (x,y,z,definition_handle), forwards to FUN_8c0c8ea4,
     * which writes offsets +0x20/+0x24/+0x28 on the definition record
     * -- defaults to (0,0,0) at creation, exact role (velocity? a
     * fixed offset? gravity?) not confirmed, no distinguishing string
     * or consumer read this pass. Ground-truthed via FUN_8c022ce8/
     * FUN_8c0c8ea4 as a real 2nd Vec3 property setter, sibling to
     * API[111]/[115]; name deliberately left generic pending more
     * evidence rather than guessing a specific physics meaning. No
     * rigid-body system exists on this port; pop shape was already
     * correct.
     *
     * IMPLEMENTED 2026-08-20 (todo.md (277)) in src/rigid_body.c -- the
     * sentence above is retracted. Stored at its documented offset; still
     * not consumed by anything, because the role is still unknown. */
    float   z   = asb_pop_float(s);
    float   y   = asb_pop_float(s);
    float   x   = asb_pop_float(s);
    int32_t def = asb_pop_int(s);
    rb_def_set_prop20(def, x, y, z);
}

static void api_113(asb_script_t *s)   /* [113] FUN_8c022d38  add_rigid_body_bounding_vertex */
{
    /* DC: pops (x,y,z,definition_handle), forwards to FUN_8c0c8ef4 --
     * confirmed via its own real error string, "Too many bounding
     * vertices added to rigid body definition.": checks the
     * definition's live vertex count against the capacity API[110]
     * allocated (the same `param_3`/vertex_count argument passed to
     * FUN_8c0c8bf8 at creation), and if there's room, appends the
     * popped point to the definition's bounding-vertex array (struct
     * offset +0x10) and increments the count. The real "build up a
     * rigid-body shape point by point after creating its definition"
     * call. Ground-truthed via FUN_8c022d38/FUN_8c0c8ef4. No
     * rigid-body system exists on this port; pop shape was already
     * correct.
     *
     * IMPLEMENTED 2026-08-20 (todo.md (277)) in src/rigid_body.c -- the
     * sentence above is retracted. The capacity check is the DC's own:
     * past it the vertex is dropped, matching an assertion that does not
     * resize. */
    float   z   = asb_pop_float(s);
    float   y   = asb_pop_float(s);
    float   x   = asb_pop_float(s);
    int32_t def = asb_pop_int(s);
    rb_def_add_vertex(def, x, y, z);
}

static void api_114(asb_script_t *s)   /* [114] FUN_8c022d88  create_simulation_world */
{
    /* DC: pops 2 ints, forwards to FUN_8c0a3d48 -- the confirmed
     * simulation-"world" allocator (real DC source names recovered
     * this session: "Simulation.h"/"Too many simulation worlds",
     * max 50 concurrent, DAT_8c151d54-counted), creating a per-object
     * physics-simulation instance that references a rigid-body
     * definition (API[110]-[113]/[115] above) by index. Same system
     * as API[110]'s create_rigid_body_definition -- see that API's
     * comment for the full architecture writeup, including the
     * cross-reference to this project's own earlier "generic mover
     * object" (grenade-flight) finding. Ground-truthed via
     * FUN_8c022d88/FUN_8c0a3d48. No rigid-body/physics-world system
     * exists on this port; pop/push shape was already correct.
     *
     * IMPLEMENTED 2026-08-20 (todo.md (277)) in src/rigid_body.c -- the
     * sentence above is retracted. Argument order read off
     * DSO_GRENADE.ASB, which pushes the object ref and then the
     * definition handle, so the definition pops first. */
    int32_t def    = asb_pop_int(s);
    int32_t obj_h  = asb_pop_int(s);
    int     world  = rb_world_create(def, obj_h);
    asb_push_ref(s, rb_world_get(world));
}

static void api_115(asb_script_t *s)   /* [115] FUN_8c022dc4  set_rigid_body_vec_field_0x2c */
{
    /* DC: pops (x,y,z,definition_handle), forwards to FUN_8c0c8fb0,
     * which writes offsets +0x2c/+0x30/+0x34 on the definition record
     * -- defaults to (0,0,0) at creation, a 3rd Vec3 property sibling
     * to API[111]/[112], exact role not confirmed (no distinguishing
     * string or consumer read this pass). Ground-truthed via
     * FUN_8c022dc4/FUN_8c0c8fb0. No rigid-body system exists on this
     * port; pop shape was already correct.
     *
     * IMPLEMENTED 2026-08-20 (todo.md (277)) in src/rigid_body.c -- the
     * sentence above is retracted. Stored at its documented offset; still
     * not consumed, same reason as API[112]. */
    float   z   = asb_pop_float(s);
    float   y   = asb_pop_float(s);
    float   x   = asb_pop_float(s);
    int32_t def = asb_pop_int(s);
    rb_def_set_prop2c(def, x, y, z);
}

static void api_116(asb_script_t *s)   /* [116] FUN_8c022e14  set_indexed_record_field_0x0 (tentative) */
{
    /* DC: pops (float, float, index) and forwards to FUN_8c0c9000,
     * which writes the 2 floats verbatim into offsets `+0`/`+4` of a
     * `0x50`-byte-stride table entry selected by `index`. Sibling of
     * API[117]/[118] below, both writing into different offsets of
     * the identical table (confirmed same base address, same stride)
     * -- together forming a 3-write group: `+0`/`+4` (this API, a
     * vec2), `+8` (API[117], a scalar), `+0xc`/`+0x10` (API[118], a
     * 2nd vec2). **No consumer of this table was found anywhere in
     * the decompiled corpus** -- only these 3 APIs write to it, and
     * nothing reads it back in `1ST_READ.BIN`'s analyzed functions --
     * so the exact purpose (2 positions + a radius/scale? a 2D curve
     * control point set?) is genuinely unresolved, not just
     * unconfirmed. **92 real corpus call sites across 92 different
     * scripts** for all 3 siblings identically, a striking 1:1 ratio.
     * Ground-truthed via FUN_8c022e14/FUN_8c0c9000. No such record
     * table exists on this port, so pop shape was already correct
     * (label-only fix). */
    asb_pop_float(s);
    asb_pop_float(s);
    asb_pop_int(s);
}

static void api_117(asb_script_t *s)   /* [117] FUN_8c022e58  set_indexed_record_field_0x8 (tentative) */
{
    /* DC: pops (float, index) and forwards to FUN_8c0c9040, which
     * writes the float into offset `+8` of the identical `0x50`-byte-
     * stride table API[116] above and API[118] below also write into
     * -- the scalar sitting between the 2 vec2 fields those 2 APIs
     * set. See API[116]'s comment for the full shared-table writeup
     * (no consumer found, purpose unresolved). Ground-truthed via
     * FUN_8c022e58/FUN_8c0c9040. No such record table exists on this
     * port, so pop shape was already correct (label-only fix). */
    asb_pop_float(s);
    asb_pop_int(s);
}

static void api_118(asb_script_t *s)   /* [118] FUN_8c022e8c  set_indexed_record_field_0xc (tentative) */
{
    /* DC: pops (float, float, index) and forwards to FUN_8c0c9070,
     * which writes the 2 floats into offsets `+0xc`/`+0x10` of the
     * identical `0x50`-byte-stride table API[116]/[117] above also
     * write into -- a 2nd vec2 field, immediately after the scalar
     * API[117] sets. See API[116]'s comment for the full shared-table
     * writeup (no consumer found, purpose unresolved). Ground-truthed
     * via FUN_8c022e8c/FUN_8c0c9070. No such record table exists on
     * this port, so pop shape was already correct (label-only fix). */
    asb_pop_float(s);
    asb_pop_float(s);
    asb_pop_int(s);
}

static void api_119(asb_script_t *s)   /* [119] FUN_8c022ed0  add_effect_marker_a(x,y,z,w, object) (tentative) */
{
    /* DC: pops 4 floats + 1 object ref; sets a flag at obj+0x78, marks
     * an entry in an external table indexed via obj+0x338, then appends
     * the 4 floats into a 16-byte-stride array at obj+0x80 (counter at
     * obj+0x1c0) — one of two parallel per-object effect-marker queues
     * (candidates: blood-decal points vs. bullet-impact points; twin
     * sibling is API[120] below). Ground-truthed via FUN_8c022ed0
     * (todo.md's "Deep re-pass 6" find). None of those DC-only fields
     * are modeled on this port's GameObject, so pop the 5 values to keep
     * the stack balanced (previous stub popped nothing — same bug class
     * as API[397] etc.). */
    asb_pop_float(s); asb_pop_float(s); asb_pop_float(s); asb_pop_float(s);
    asb_pop_int(s);
}

static void api_120(asb_script_t *s)   /* [120] FUN_8c022f78  add_effect_marker_b(x,y,z,w, object) (tentative) */
{
    /* DC: byte-identical to API[119] above except it writes into the
     * second marker array (obj+0x120, counter at obj+0x1c4) — the twin
     * sibling of the same effect-marker pair. Ground-truthed via
     * FUN_8c022f78. Pop the 5 values (previous stub popped nothing —
     * same bug class as API[397] etc.). */
    asb_pop_float(s); asb_pop_float(s); asb_pop_float(s); asb_pop_float(s);
    asb_pop_int(s);
}

static void api_121(asb_script_t *s)   /* [121] FUN_8c023020  notify_simulation_world_owner(object_handle) (tentative) */
{
    /* DC: pops 1 int (object handle), forwards to FUN_8c0cfc8c — the
     * EXACT SAME rigid-body simulation-world pool scanner `API[122]`'s
     * comment already confirms (`DAT_8c151d54`-counted, matches by
     * `entry->0x24->0x38 == handle`). If a matching entry is found,
     * calls `FUN_8c0a6b04(*(entry+0x24))` — forwards the entry's own
     * `+0x24` sub-pointer (the same field the scan itself matches on)
     * into an unexamined function. Reads as another entry point into
     * the confirmed rigid-body/simulation-world cluster (`API[111]`-
     * `[123]`), likely a query/notify on an object's simulation-world
     * membership. 1 real corpus call site (`S22_GS.ASB`). Ground-
     * truthed via FUN_8c023020/FUN_8c0cfc8c. No such simulation-world
     * system exists on this port, so pop the handle (previous stub
     * already did this correctly — label-only fix).
     *
     * IMPLEMENTED 2026-08-20 (todo.md (277)) in src/rigid_body.c -- but
     * only halfway: this resolves the world and stops there. FUN_8c0a6b04
     * was not read, and one corpus call site is nothing to calibrate an
     * implementation against. */
    rb_world_notify_owner(asb_pop_int(s));
}

static void api_122(asb_script_t *s)   /* [122] FUN_8c02305c  reset_simulation_world_for_object (tentative) */
{
    /* DC: pops 1 ref (object handle), forwards to FUN_8c0cfc8c, which
     * linearly scans the confirmed rigid-body simulation-world pool
     * (DAT_8c151d54-counted, up to 50 -- the exact pool API[114]/
     * create_simulation_world above allocates into) for the one entry
     * whose `entry->field_0x24->field_0x38` matches the popped object
     * ref, then zeroes that world instance's own first field (offset
     * 0) if found. Reads as "find this object's physics-simulation
     * world and clear/detach its lead field" -- plausibly disabling or
     * resetting that object's rigid-body simulation (e.g. on despawn
     * or a scripted "stop tumbling/settle" event), though the exact
     * semantic of offset 0 (an active flag? an assigned rigid-body-
     * definition index?) isn't individually confirmed, hence
     * "(tentative)". **225 real corpus call sites across 90 scripts**
     * -- high usage for a physics-detail call, consistent with this
     * being routine per-object cleanup rather than a rare edge case.
     * Ground-truthed via FUN_8c02305c/FUN_8c0cfc8c; see API[110]/[114]
     * above for the shared rigid-body/simulation-world architecture
     * writeup. No rigid-body system exists on this port, so pop the 1
     * ref to keep the stack balanced (previous stub already popped 1
     * value, just typed as an int -- retyped to a ref, no behavioral
     * change since both are 4-byte pops in this VM).
     *
     * IMPLEMENTED 2026-08-20 (todo.md (277)) in src/rigid_body.c -- the
     * sentence above is retracted. Zeroing the world's lead field is what
     * the DC does; here that also parks the body's velocity. */
    rb_world_reset_for_object((int)(intptr_t)asb_pop_ref(s));
}

static void api_123(asb_script_t *s)   /* [123] FUN_8c023090  finalize_rigid_body_scale_from_vertices (tentative) */
{
    /* DC: pops 1 int (rigid-body definition handle), forwards to
     * FUN_8c0c8d3c, a heavy-float-math pass over the SAME 0x50-byte-
     * stride rigid-body-definition record API[110]/create_rigid_body_
     * definition allocates: iterates every bounding vertex the
     * definition has accumulated via API[113]/add_rigid_body_bounding_
     * vertex (the exact vertex-array pointer + count fields API[113]
     * writes to), sums per-axis dot-product-style terms across all of
     * them, then writes 3 reciprocal results into struct offsets
     * **+0x14/+0x18/+0x1c -- the identical 3 fields API[111]/
     * set_rigid_body_scale already ground-truthed as a per-axis scale
     * vector** (confirmed defaulting to (1.0,1.0,1.0) at creation).
     * Reads as "auto-derive/recompute this rigid body's scale vector
     * from its own accumulated bounding-vertex extents" -- a finalize
     * step run once after all bounding vertices are added, overriding
     * whatever API[111] set directly (or the (1,1,1) creation
     * default). Only 2 real corpus call sites across 2 scripts,
     * consistent with a one-time finalize call rather than a per-frame
     * or even per-spawn operation. Ground-truthed via FUN_8c023090/
     * FUN_8c0c8d3c; see API[110]/[111]/[113] above for the shared
     * rigid-body architecture writeup. No rigid-body system exists on
     * this port; pop shape was already correct.
     *
     * IMPLEMENTED 2026-08-20 (todo.md (277)) in src/rigid_body.c -- the
     * sentence above is retracted. FUN_8c0c8d3c's arithmetic SHAPE is
     * transcribed (per-axis sums over the bounding vertices, three
     * reciprocals written back), which is textbook
     * inverse-inertia-from-a-point-cloud; that reading is not claimed as
     * confirmed. */
    rb_def_finalize(asb_pop_int(s));
}

static void api_124(asb_script_t *s)   /* [124] FUN_8c023250  create_camera */
{
    /* DC: pops 1 int (mode), calls FUN_8c0326fc(mode, 0xffffffff, mode) —
     * the 15-mode camera constructor — and pushes the resulting camera
     * handle. Ground-truthed via FUN_8c023250 (todo.md's "Deep re-pass
     * 7" find, high-confidence). This port's camera (sdk/impl/camera.c)
     * is a single global "active camera", not a multi-instance/handle
     * table, so there's no real handle to return — pop the mode and push
     * a -1 sentinel instead of leaving the stack unbalanced (previous
     * stub did neither — same bug class as API[397] etc.). */
    asb_pop_int(s);
    asb_push_int(s, -1);
}

static void api_125(asb_script_t *s)   /* [125] set_camera_target_position_ex (tentative) — FUN_8c023284 */
{
    /* DC: pops 3 floats + 1 int (camera slot), forwards to FUN_8c032fea.
     * Structurally near-identical to the confirmed API[132]/
     * set_camera_target_position above: resolves the same camera-slot
     * pool (`&DAT_8c2051d0[slot]`), and checks the SAME `+0xa8` bit `0x8`
     * to choose between writing the XYZ into `+0x9c` (normal look-at-
     * target) or `+0xc0` (alternate slot-mode-5 target) — but this
     * variant additionally checks `+0xa8` bit `0x4`: when set, it ALSO
     * mirrors the XYZ into the shared "no dedicated camera"/follow-
     * camera-mode-0 global block (`_DAT_8c205960`/`_64`/`_5c`/`_68`, see
     * the "Third-person follow camera" row) before writing `+0x9c` too.
     * Unconditionally also stamps a 3rd trailing field trio, `+0x148`/
     * `+0x14c`/`+0x150` (role not confirmed — not touched by API[132]'s
     * callee at all). Reads as an overload/variant of API[132] that
     * additionally keeps the shared follow-camera globals in sync. 20
     * real corpus call sites across 5 scripts, e.g. `5060HZ.ASB` (the
     * confirmed display/refresh-rate settings screen) — consistent with
     * positioning a preview/demo camera behind that settings menu.
     * Ground-truthed via FUN_8c023284/FUN_8c032fea; see API[132] above
     * for the shared camera-slot-pool writeup.
     *
     * 2026-07-29: IMPLEMENTED against the new camera-slot table (see
     * camera.h). Re-disassembled FUN_8c023284 directly this pass to pin
     * the argument order, which the earlier comment left implicit: it
     * pops 3 floats then 1 int, so the push order is (slot, x, y, z),
     * and it calls FUN_8c032fea(slot, fr4=x, fr5=y, fr6=z). Corpus check
     * of all 20 call sites: the slot is a literal at 19 of them, spread
     * over {1, 7, 10, 12, 13, 36, 37} and **never 0** -- so on this port
     * these all land in slot storage and none of them yanks the live
     * camera. That is the honest outcome, not a workaround: those are
     * scripted/cutscene camera instances this port has no equivalent
     * for. The slot-0 write-through exists so the behaviour is right if
     * a script ever does use it. */
    float z = asb_pop_float(s);
    float y = asb_pop_float(s);
    float x = asb_pop_float(s);
    int   slot = asb_pop_int(s);
    camera_slot_set_target(slot, x, y, z);
}

static void api_126(asb_script_t *s)   /* [126] FUN_8c0232d4  get_camera_position_via_outparams (tentative, corrected) */
{
    /* DC: pops 4 ints, forwards them to FUN_8c03314c. CORRECTION: this
     * is a GETTER, not a "setter" as its neighbor's comment framing
     * suggested — traced this round: `FUN_8c03314c` treats 3 of the 4
     * popped values as OUTPUT pointers and WRITES the selected camera
     * slot's `+0x9c`/`+0xa0`/`+0xa4` position fields (the exact same
     * fields `API[132]`'s confirmed setter comment already documents
     * as the "look-at-target" position) through them, gated by the
     * same `+0xa8` bit `0x4`/`0x8` mode branches the rest of this
     * camera cluster shares. Same output-pointer ("ADDR_A"-style)
     * convention `API[130]`'s own comment already flags elsewhere in
     * this cluster. Ground-truthed via FUN_8c0232d4/FUN_8c03314c.
     *
     * 2026-07-29: IMPLEMENTED as the read half of the API[125] pair.
     * Re-disassembled both this pass: FUN_8c0232d4 pops 4 ints and calls
     * FUN_8c03314c(r4=4th pop, r5=3rd, r6=2nd, r7=1st), and FUN_8c03314c
     * writes the slot's target through r5/r6/r7 in x/y/z order -- so the
     * push order is (slot, &x, &y, &z), the mirror image of API[125]'s.
     * That the setter and getter touch the identical +0x9c..+0xa4 trio is
     * what makes the pair mutually confirming; the "targets addresses
     * this port doesn't share the DC's memory map with" note was wrong,
     * the popped values are this VM's own by-ref slots (same convention
     * as API[17]/get_object_position). Only 1 corpus call site, in
     * 5060HZ.ASB, with slot 10. Leaves the out-params untouched when the
     * slot was never written, rather than answering (0,0,0). */
    void *ref_z = asb_pop_out(s);
    void *ref_y = asb_pop_out(s);
    void *ref_x = asb_pop_out(s);
    int   slot  = asb_pop_int(s);
    float t[3];
    if (camera_slot_get_target(slot, t)) {
        if (ref_x) memcpy(ref_x, &t[0], 4);
        if (ref_y) memcpy(ref_y, &t[1], 4);
        if (ref_z) memcpy(ref_z, &t[2], 4);
    }
}

static void api_127(asb_script_t *s)   /* [127] FUN_8c023318  set_camera_param_c(a,b,c,d) (tentative) */
{
    /* DC: pops 4 ints, forwards them to a sibling camera-parameter
     * setter (FUN_8c0331f6). Ground-truthed via FUN_8c023318. Same
     * camera-cluster situation as API[125] above — pop the 4 values
     * (previous stub popped nothing — same bug class as API[397] etc.). */
    asb_pop_int(s); asb_pop_int(s); asb_pop_int(s); asb_pop_int(s);
}

static void api_128(asb_script_t *s)   /* [128] FUN_8c02335c  set_camera_param_d(f, a, b) (tentative) */
{
    /* DC: pops 1 float (discarded immediately by the DC body itself) +
     * 2 ints, forwards to a sibling camera-parameter setter
     * (FUN_8c033660). Ground-truthed via FUN_8c02335c. Same camera-
     * cluster situation as API[125] above — pop the 3 values (previous
     * stub popped nothing — same bug class as API[397] etc.). */
    asb_pop_float(s);
    asb_pop_int(s); asb_pop_int(s);
}

static void api_129(asb_script_t *s)   /* [129] FUN_8c0233a0  reset_camera_blend_weights (tentative) */
{
    /* DC: pops 3 floats + 1 int, forwards to FUN_8c0336c4 — now traced:
     * on the confirmed camera-slot pool (`&DAT_8c2051d0`), clears
     * `slot+0xac = 0` and sets `slot+0x174`/`slot+0x170 = 1.0f` — reads
     * as resetting a pair of blend/interpolation weight fields back to
     * "fully weighted" defaults, i.e. a "cancel any in-progress camera
     * transition" call. Ground-truthed via FUN_8c0233a0/FUN_8c0336c4.
     * Same camera-cluster situation as API[125] above — pop the 4 values
     * (previous stub already did this correctly — label-only fix). */
    asb_pop_float(s); asb_pop_float(s); asb_pop_float(s);
    asb_pop_int(s);
}

static void api_130(asb_script_t *s)   /* [130] FUN_8c0233e8  get_camera_squared_outparams (tentative) */
{
    /* DC: pops 4 ints; 3 of them are used as *output* pointers passed to
     * an untraced FUN_8c033460, then the DC squares whatever that
     * function wrote through them in place. Ground-truthed via
     * FUN_8c0233e8 (todo.md's "squared distance/speed threshold" find).
     * Unlike API[183]'s safe ADDR_A out-parameter write, FUN_8c033460's
     * own effect on those pointers is completely unresolved, so
     * attempting the write here would be a guess, not a ground-truthed
     * port — pop the 4 values only to keep the stack balanced (previous
     * stub popped nothing — same bug class as API[397] etc.). */
    asb_pop_int(s); asb_pop_int(s); asb_pop_int(s); asb_pop_int(s);
}

static void api_131(asb_script_t *s)   /* [131] FUN_8c023450  set_camera_rotation_degrees(slot,rx,ry,rz) */
{
    /* DC: pops 3 floats + 1 int, forwards them (after computed scaling)
     * to a sibling camera-parameter setter (FUN_8c03335e). Ground-
     * truthed via FUN_8c023450.
     *
     * 2026-07-29: the "(after computed scaling)" hand-wave is now
     * resolved, and it names the API. The scale factor is the literal at
     * 0x8c0234b0, read out of the ROM this pass: **0.01745329**, i.e.
     * pi/180 -- so all three floats are **angles in degrees**, converted
     * to radians before the call. FUN_8c03335e then writes them into the
     * camera instance's +0x90/+0x94/+0x98, the field trio immediately
     * below the +0x9c look-at target API[125]/[126] use, and mirrors them
     * into the globals 0x8c205950/54/58 -- exactly parallel to how
     * FUN_8c032fea mirrors the target into 0x8c20595c/60/64. Both writes
     * are gated on the instance's +0xa8 bit 0x4. That makes this the
     * camera's **rotation**, and "set_camera_param_scaled" was a
     * placeholder name, not a finding.
     *
     * Wired to the camera-slot table. Only 1 corpus call site, and its
     * slot index is computed rather than literal, so this is
     * infrastructure for correctness rather than something that visibly
     * changes the game today. */
    float rz = asb_pop_float(s);
    float ry = asb_pop_float(s);
    float rx = asb_pop_float(s);
    int   slot = asb_pop_int(s);
    camera_slot_set_rotation_deg(slot, rx, ry, rz);
}

static void api_132(asb_script_t *s)   /* [132] FUN_8c0234bc  set_camera_target_position */
{
    /* DC: pops 2 ints + 3 floats, forwards to FUN_8c0335a6 -- re-traced
     * 2026-07-17: given a camera slot index (into the pool at
     * &DAT_8c2051d0, the same base the mode-15/0x1000-flag setter
     * FUN_8c03550c uses -- see the "Third-person follow camera" row),
     * writes the 3 popped floats as an XYZ position into that camera's
     * `+0xb0`/`+0xb4`/`+0xb8` fields plus the 5th popped value into
     * `+0xbc`, then copies that position into EITHER `+0x9c` (the normal
     * look-at-target field) or `+0xc0` (the alternate slot mode `5`
     * redirects target storage to, per the same row's mode-flag
     * writeup) depending on the camera's own `+0xa8` bit `0x8`, and
     * finally calls `FUN_8c0a7a12` on it -- reads as "set/blend this
     * camera's look-at target to (x,y,z)," respecting whichever mode
     * the camera is currently in. This is a genuine, confirmed instance
     * of the "camera-parameter setter cluster" -- not every sibling in
     * this range does the same thing (compare `API[135]` below, which
     * writes 3 non-contiguous scalar fields, not one XYZ vector), so
     * this finding does NOT generalize to the rest of the cluster
     * automatically. Ground-truthed via FUN_8c0234bc/FUN_8c0335a6. Same
     * camera-cluster situation as API[125] above — pop the 5 values
     * (previous stub popped nothing — same bug class as API[397] etc.). */
    asb_pop_int(s);
    asb_pop_float(s); asb_pop_float(s); asb_pop_float(s);
    asb_pop_int(s);
}

static void api_133(asb_script_t *s)   /* [133] FUN_8c023518  spawn_camera_focus_dummy(dir, name) (tentative) */
{
    /* DC: pops 2 refs (dir, name), loads the type-0x22 named resource
     * (FUN_8c0bfd46), inits it (FUN_8c099200), loads an animation clip
     * into the object-type descriptor table (FUN_8c0bcf24 — the same
     * anim-loading call documented for API[88]), and only then spawns
     * it via the confirmed generic spawn function FUN_8c09934a — the
     * result handle is stored into a global (_DAT_8c270e10), not
     * pushed back to the VM stack. Sits embedded in the camera-
     * parameter API cluster (API[124]-[141]), so type 0x22 is plausibly
     * a camera-focus/target dummy object — not confirmed (see AGENTS.md/
     * todo.md's "Deep re-pass 8" finding). This is a genuinely bigger
     * subsystem than a simple stack-shape fix (resource+anim loading
     * into the unparsed object-type descriptor table), deliberately
     * left unimplemented rather than guessed at — but the pop shape
     * itself is certain: pop the 2 refs to keep the stack balanced
     * (previous stub popped nothing — same bug class as API[397] etc.). */
    asb_pop_ref(s);
    asb_pop_ref(s);
}

static void api_134(asb_script_t *s)   /* [134] FUN_8c0235bc  set_camera_param_e(7 floats, idx) (tentative) */
{
    /* DC: pops 7 floats + 1 int, forwards them to a sibling camera-
     * parameter setter (FUN_8c03377c). Ground-truthed via FUN_8c0235bc.
     * Same camera-cluster situation as API[125] above — pop the 8 values
     * (previous stub popped nothing — same bug class as API[397] etc.). */
    asb_pop_float(s); asb_pop_float(s); asb_pop_float(s); asb_pop_float(s);
    asb_pop_float(s); asb_pop_float(s); asb_pop_float(s);
    asb_pop_int(s);
}

static void api_135(asb_script_t *s)   /* [135] FUN_8c023634  set_camera_param_f(x,y,z,idx) (tentative) */
{
    /* DC: pops 3 floats + 1 int, forwards them to a sibling camera-
     * parameter setter (FUN_8c0337e8). Ground-truthed via FUN_8c023634.
     * Same camera-cluster situation as API[125] above — pop the 4 values
     * (previous stub popped nothing — same bug class as API[397] etc.). */
    asb_pop_float(s); asb_pop_float(s); asb_pop_float(s);
    asb_pop_int(s);
}

static void api_136(asb_script_t *s)   /* [136] FUN_8c023684  set_camera_param_g(f, idx) (tentative) */
{
    /* DC: pops 1 float + 1 int, forwards them to a sibling camera-
     * parameter setter (FUN_8c033844). Ground-truthed via FUN_8c023684.
     * Same camera-cluster situation as API[125] above — pop the 2 values
     * (previous stub popped nothing — same bug class as API[397] etc.). */
    asb_pop_float(s);
    asb_pop_int(s);
}

static void api_137(asb_script_t *s)   /* [137] FUN_8c0236b8  set_camera_fov_degrees(slot, fov_deg) */
{
    /* DC: pops (float, camera_slot_index). Resolves the slot via the
     * confirmed camera-slot array (`&DAT_8c2051d0`) and stores a
     * FOV-derived scale into `camera+0x124`. If the resolved slot is the
     * currently *active* camera (`== DAT_8c148848`), also mirrors the
     * computed value into `_DAT_8c23fcb0`, a shortcut global for the
     * active camera's own copy of this parameter. 56 real corpus call
     * sites across 56 different scripts (1:1).
     *
     * 2026-07-29: the two constants and FUN_8c124ba4 are now read out,
     * and they turn the "classic focal-length formula shape" into the
     * exact formula:
     *
     *     camera[0x124] = (0.5 * DAT_8c23fcc4) / tanf(fov * 0.008726646)
     *
     * 0.008726646 is **pi/360**, and FUN_8c124ba4 is **tanf** (it opens
     * with an infinity check against 0x7f800000). pi/360 = (pi/180)/2, so
     * the popped float is the **full FOV in degrees** and the stored value
     * is 0.5*screen_dim/tan(half_fov) -- a projection distance in pixels.
     * DAT_8c23fcc4 traces back to **640, the screen width**, making it a
     * HORIZONTAL FOV; see camera_slot_set_fov_deg() in sdk/impl/camera.c
     * for that chain and the one soft spot in it. Every one of the 56
     * corpus call sites passes **80.0**.
     *
     * CORRECTION to the previous comment, which had the slot gate
     * backwards: it claimed the call "only acts if the index is > 9", but
     * **all 56 corpus call sites pass slot 0** -- under that reading every
     * real call in the shipped game would be a no-op. The `cmp/ge` at
     * 0x8c0236d4 gates the other way: it proceeds for slot <= 10.
     *
     * IMPLEMENTED: slot 0 is this port's main camera (see camera.h), and
     * camera_update() already eases fov_y toward target_fov, so this is a
     * real, visible effect -- the one member of this cluster that the
     * shipped scripts actually exercise. */
    float fov_deg = asb_pop_float(s);
    int   slot    = asb_pop_int(s);
    camera_slot_set_fov_deg(slot, fov_deg);
}

static void api_138(asb_script_t *s)   /* [138] FUN_8c023758  set_camera_param_h(a,b,c) (tentative) */
{
    /* DC: pops 3 ints, forwards them to a sibling camera-parameter
     * setter (FUN_8c0338dc). Ground-truthed via FUN_8c023758. Same
     * camera-cluster situation as API[125] above — pop the 3 values
     * (previous stub popped nothing — same bug class as API[397] etc.). */
    asb_pop_int(s); asb_pop_int(s); asb_pop_int(s);
}

static void api_139(asb_script_t *s)   /* [139] FUN_8c023794  set_camera_globals_noop (confirmed genuine no-op) */
{
    /* DC: pops 4 floats -- and the real DC function is a confirmed
     * genuine no-op: each popped value is passed straight through a
     * chain of 4 nested `FUN_8c0dc178` (pop-float helper) calls with
     * no store, no side-effect global write, and no other function
     * call anywhere in the body. Sits directly before `API[140]`/
     * `get_squared_camera_globals` above (the confirmed 4-way getter
     * for the shared "no dedicated camera" global block, `_DAT_
     * 8c20596c`-`0x205978`) -- structurally this reads like it *should*
     * be that getter's setter counterpart, but the real DC body simply
     * discards all 4 popped values instead of writing them anywhere.
     * 55 real corpus call sites across 55 different scripts (1:1) --
     * real scripts call this expecting an effect that never happens on
     * the real DC either, not just on this port. Ground-truthed via
     * FUN_8c023794. Pop the 4 values to match (previous stub already
     * did this correctly -- label-only fix). */
    asb_pop_float(s);
    asb_pop_float(s);
    asb_pop_float(s);
    asb_pop_float(s);
}

static void api_140(asb_script_t *s)   /* [140] FUN_8c0237cc  get_squared_camera_globals */
{
    /* DC: pops 4 ints; 2 of them are used as *output* pointers passed to
     * FUN_8c0389c4, then the DC squares whatever that function wrote
     * through them in place — same shape as API[130] above. Re-traced
     * 2026-07-17: FUN_8c0389c4 itself is a plain 4-way getter, copying 4
     * FIXED shared globals (`_DAT_8c20596c`/`0x205970`/`0x205974`/
     * `0x205978`) into its 4 output pointers, unconditionally — no
     * per-call selection logic at all. These addresses are the exact
     * continuation of the already-documented shared "no dedicated
     * camera" global block (`DAT_8c205950`-`968`, written when a camera's
     * `+0xa8` bit `0x4`/mode `0` is set — see the "Third-person follow
     * camera" row). **Correction**: this and its neighbors were
     * previously described as all "forwarding to sibling functions in
     * the `0x8c0335xx`-`0x8c0338xx` range" (the per-camera-instance
     * parameter-setter cluster) — `API[140]` does NOT: `FUN_8c0389c4`
     * lives at `0x8c0389c4`, a different range entirely, and it's a
     * getter of shared globals, not a setter of a per-instance camera
     * struct — so this API is better described as reading 2 of the 4
     * shared "no-camera" fallback values (squared, e.g. for a
     * distance-squared comparison) rather than a camera-instance
     * parameter setter. Which 2 of the 4 fields specifically (FOV?
     * near/far planes? a fog distance?) wasn't identified — no string
     * literal or other confirming evidence. Ground-truthed via
     * FUN_8c0237cc/FUN_8c0389c4; pop the 4 values only (previous stub
     * popped nothing — same bug class as API[397] etc.). */
    asb_pop_int(s); asb_pop_int(s); asb_pop_int(s); asb_pop_int(s);
}

static void api_141(asb_script_t *s)   /* [141] FUN_8c023828  set_camera_param_i(a,b,x,y,z,idx) (tentative) */
{
    /* DC: pops 3 ints + 3 floats, forwards them to a sibling camera-
     * parameter setter (FUN_8c033724). Ground-truthed via FUN_8c023828.
     * Same camera-cluster situation as API[125] above — pop the 6 values
     * (previous stub popped nothing — same bug class as API[397] etc.). */
    asb_pop_int(s); asb_pop_int(s);
    asb_pop_float(s); asb_pop_float(s); asb_pop_float(s);
    asb_pop_int(s);
}

static void api_142(asb_script_t *s)   /* [142] FUN_8c023888  get_active_camera_slot -- was mislabeled "get_scene_flag" */
{
    /* CORRECTED 2026-07-29 together with API[143]/[144]; see api_143 below
     * for the chain that identified all three. FUN_8c023888 is a one-line
     * read of _DAT_8c2055d0, the slot index API[143] writes. Scripts really
     * do save it before switching and restore it afterwards -- the old
     * comment's observation was right, only its subject was wrong: what they
     * save and restore is which camera is live. */
    asb_push_int(s, camera_slot_get_active());
}

static void api_143(asb_script_t *s)   /* [143] FUN_8c0238a8  set_active_camera_slot -- was mislabeled "set_scene_flag" */
{
    /* CORRECTED 2026-07-29. The old name was a guess, and the port then
     * implemented the guess: it stored the value in a private
     * `g_asb_game_state` and fired a white screen flash on every change --
     * 481 corpus call sites flashing the screen for something the game never
     * flashes.
     *
     * The chain is unambiguous. FUN_8c0238a8 compares the popped int against
     * DAT_8c14884c, gates on the global mode helper FUN_8c073980 (already
     * used elsewhere in this file for cutscene mode reads), then calls
     * FUN_8c037520 -> FUN_8c032a72. That last one indexes
     * `&DAT_8c2051d0 + slot*4` -- the camera instance table this project
     * already ground-truthed (see camera.h's block comment) -- and on a null
     * entry prints the embedded literal "%d No such camera!". It is the
     * active-camera selector, and _DAT_8c2055d0 is the selected slot.
     *
     * That also closes camera.h's own "slot 0 is hardcoded as the main
     * camera" limitation: the selector existed all along, behind this name.
     *
     * Not modeled: FUN_8c037520's extra work for slots 7 and 8, and its
     * refusal to switch while the global mode is 0xe. Both need subsystems
     * this port does not have, and guessing at them is what produced the
     * behaviour being removed here. */
    int slot = asb_pop_int(s);
    if (camera_slot_set_active(slot))
        fprintf(stderr, "[asb] camera slot -> %d  (%s)\n",
                slot, s->name ? s->name : "?");
}

static void api_144(asb_script_t *s)   /* [144] FUN_8c02392c  set_active_camera_slot_blended -- was mislabeled "set_scene_flag_with_fade" */
{
    /* Same correction as API[143] above, and the same fabricated screen fade
     * removed. FUN_8c02392c pops four floats and one int and, only when the
     * int differs from DAT_8c14884c (the active slot), forwards all five to
     * FUN_8c03745c -- the blended sibling of API[143]'s immediate switch.
     * The four floats are its blend parameters, not a fade colour.
     *
     * This port has no camera-transition blender, so the switch is applied
     * immediately and the blend parameters are dropped. That is a visible
     * simplification (a cut instead of an ease) and is stated rather than
     * papered over -- but it puts the camera where the script asked for it,
     * which flashing the screen never did. */
    float blend = asb_pop_float(s);
    asb_pop_float(s); asb_pop_float(s); asb_pop_float(s);
    int slot = asb_pop_int(s);
    if (camera_slot_set_active(slot))
        fprintf(stderr, "[asb] camera slot -> %d (blend=%.2f, applied as a cut)"
                "  (%s)\n", slot, (double)blend, s->name ? s->name : "?");
}

static void api_145(asb_script_t *s)   /* [145] FUN_8c023998  set_global_param_block_a(a, b, c, d, e) (tentative, low confidence) */
{
    /* DC: pops 5 ints, forwards them to FUN_8c035844 — now traced: a
     * trivial unconditional 5-field flat store into 5 adjacent globals
     * (`DAT_8c148874`/`878`/`87c`/`880`/`884`), no computation, no
     * consumer traced this pass. `API[146]` below is a near-identical
     * sibling writing into the very next 5 globals (`DAT_8c148888`
     * onward) — likely a paired settings block (e.g. 2 related config
     * sets), but not confirmed. 7 real corpus call sites e.g.
     * `S01_04_MOVIE.ASB`/`S41_46_BANK.ASB`. Ground-truthed via
     * FUN_8c023998/FUN_8c035844. Pop the correct count to keep the
     * stack balanced (previous stub already did this correctly —
     * label-only fix); the target globals aren't modeled on this port. */
    asb_pop_int(s); asb_pop_int(s); asb_pop_int(s); asb_pop_int(s); asb_pop_int(s);
}

static void api_146(asb_script_t *s)   /* [146] FUN_8c0239ec  set_global_param_block_b(a, b, c, d, e) (tentative, low confidence) */
{
    /* DC: pops 5 ints, forwards them to FUN_8c035888 — now traced: the
     * exact same shape as `API[145]` above (trivial 5-field flat store,
     * no computation), writing into the 5 globals immediately following
     * `API[145]`'s own target (`DAT_8c148888`/`88c`/`890`/`894`/`898`).
     * See `API[145]`'s comment for the paired-block framing. Ground-
     * truthed via FUN_8c0239ec/FUN_8c035888. Pop the correct count
     * (previous stub already did this correctly — label-only fix); the
     * target globals aren't modeled on this port. */
    asb_pop_int(s); asb_pop_int(s); asb_pop_int(s); asb_pop_int(s); asb_pop_int(s);
}

static void api_147(asb_script_t *s)   /* [147] init_camera_transition_queue — FUN_8c023a40 -> FUN_8c0375c4 */
{
    /* DC: takes no VM operand — forwards the calling script's own pointer
     * into FUN_8c0375c4, which lazily arena-allocates a singleton 0x244-
     * byte struct (`_DAT_8c2055d4`) on first call and zeroes its state
     * fields (active flag, queue head/tail, entry count) on every call.
     * Ground-truthed this session as the **head of a queued camera-
     * transition/switch system**: `_DAT_8c2055d4[5..]` holds a FIFO of
     * 0x1c-byte entries (camera id/mode + optional target vec3 pair +
     * duration), drained one at a time per-frame by FUN_8c0376d2 (an
     * internal tick, not itself CALL_API-facing) via either
     * FUN_8c037520/`activate_camera(id)` (instant switch) or
     * FUN_8c03745c (switch + set target vectors) — both of which funnel
     * into FUN_8c032a72, which validates the camera index against a
     * table and hard-errors `"No such camera %d"` if invalid, then
     * dispatches to one of several camera-type-specific setup functions
     * based on flag bits on the camera record. `API[148]`/`[149]` below
     * are this queue's enqueue/cancel counterparts. No return value.
     * Ground-truthed via FUN_8c023a40 -> FUN_8c0375c4 -> FUN_8c0376d2/
     * FUN_8c037520/FUN_8c037620/FUN_8c032a72. No queued-camera-transition
     * system exists on this port, so this stays a no-op. Correct empty
     * shape already. */
    (void)s;
}

static void api_148(asb_script_t *s)   /* [148] queue_camera_transition(vec_a, vec_b, camera_id, extra) (tentative field mapping) — FUN_8c023a58 -> FUN_8c037620 */
{
    /* DC: pops 4 floats then 2 ints (6 total), forwards them to
     * FUN_8c037620 — the **enqueue** call for API[147]'s camera-
     * transition FIFO: appends a new 0x1c-byte entry (camera id/mode,
     * a flag distinguishing "instant switch" from "switch + set target"
     * — set when all 4 popped floats are exactly 0 — and the target
     * vec3 pair otherwise) to `_DAT_8c2055d4`'s queue, incrementing its
     * entry count. Exact per-field mapping of the 6 popped values onto
     * FUN_8c037620's 4-float/1-int/1-float decompiled signature is
     * uncertain (SH4 paired-single register packing noise), hence
     * "tentative" — but the queue-append structure itself is solid.
     * No return value. Ground-truthed via FUN_8c023a58 -> FUN_8c037620.
     * Pop the correct shape (previous stub popped nothing — same bug
     * class as API[397] etc.); no queue system exists on this port, so
     * FUN_8c037620's effect isn't implemented. */
    asb_pop_float(s); asb_pop_float(s); asb_pop_float(s); asb_pop_float(s);
    asb_pop_int(s); asb_pop_int(s);
}

static void api_149(asb_script_t *s)   /* [149] cancel_camera_transition_queue — FUN_8c023ac0 -> FUN_8c0377dc */
{
    /* DC: takes no VM operand — forwards the calling script's own pointer
     * into FUN_8c0377dc, API[147]'s **cancel** counterpart: if the queue
     * is active (`*_DAT_8c2055d4 != 0`), immediately activates the saved
     * "default" camera (`FUN_8c037520(_DAT_8c2055d4[3])`) instead of
     * whatever transition was in flight, then resets the queue's state
     * fields to empty — same struct/subsystem as API[147]/[148]. No
     * return value. Ground-truthed via FUN_8c023ac0 -> FUN_8c0377dc.
     * No queued-camera-transition system exists on this port, so this
     * stays a no-op. Correct empty shape already. */
    (void)s;
}

static void api_150(asb_script_t *s)   /* [150] set_camera_track_target (tentative) — FUN_8c023ad8 -> FUN_8c037d68 (now traced) */
{
    /* DC: pops 3 floats, forwards them to FUN_8c037d68 (previously
     * untraced) -- a trivial setter: `DAT_8c14885c=x; DAT_8c148860=y;
     * DAT_8c148864=z;`. These are the exact "camera-parameter-cluster
     * globals" API[151]/`update_camera_tracking`'s own comment already
     * cites (`DAT_8c148860`/`DAT_8c148864`/`DAT_8c148848`) -- confirmed
     * by tracing `FUN_8c0339e4`/`FUN_8c033d9c` (API[151]'s callee and a
     * related camera-math function), both of which READ this exact
     * global trio as a 3-float target point, blend it against the
     * confirmed player-object handle (`_DAT_8c2e1a38`), and write the
     * smoothed result into the camera's `+0x118`/`+0x11c` fields --
     * exactly the fields API[151]'s writeup already describes. Reads as
     * the setter half of the camera auto-tracking pair API[151] already
     * documents as the updater/blend half: this stashes the raw target
     * point, API[151] smooths the camera toward it each tick. 12 real
     * corpus call sites, e.g. LICENCE_A04.ASB (bike-race license test
     * scripts) -- fits a scripted camera-follow-target setup for a
     * driving test course. Ground-truthed via FUN_8c023ad8/FUN_8c037d68/
     * FUN_8c0339e4; see API[151] below for the shared cluster.
     *
     * 2026-07-25: IMPLEMENTED, and the previous "No such camera-tracking
     * system exists on this port" note is retracted -- the port's Camera
     * has always had a look-at `target[]` for API[151] to ease toward.
     * Pop order is z, y, x, the LIFO convention every other multi-float
     * API in this file follows. The point is only stashed here; API[151]
     * is what actually moves the camera, exactly as on the DC. */
    float z = asb_pop_float(s);
    float y = asb_pop_float(s);
    float x = asb_pop_float(s);
    g_cam_track_target[0] = x;
    g_cam_track_target[1] = y;
    g_cam_track_target[2] = z;
    g_cam_track_valid     = 1;
}

static void api_151(asb_script_t *s)   /* [151] update_camera_tracking(rate) (tentative) — FUN_8c023b18 -> FUN_8c0339e4 */
{
    /* DC: pops 1 float (rate), scales it by a fixed constant
     * (`DAT_8c023b44`), and forwards it plus a fixed global object
     * `_DAT_8c2051f0` to FUN_8c0339e4. Structural evidence points to a
     * **camera auto-tracking/aim-toward-player update**: it writes the
     * confirmed player-object handle (`_DAT_8c2e1a38`) into
     * `_DAT_8c2051f0+0xac`, references the confirmed camera-parameter-
     * cluster globals `DAT_8c148860`/`DAT_8c148864`/`DAT_8c148848`
     * (the latter tied to `FUN_8c032a72`'s active-camera pointer), and
     * computes a smoothed direction/angle (magnitude-threshold-gated
     * blend between two branches) written into `_DAT_8c2051f0+0x118`/
     * `+0x11c`. `_DAT_8c2051f0` itself sits in the same address
     * neighbourhood as the confirmed camera-transition-queue singleton
     * (`_DAT_8c2055d4`/`API[147]`) and the mega-init's own camera-
     * adjacent reset (`_DAT_8c2050e0`), consistent with being a camera
     * (or camera-target) object. Exact per-field semantics not fully
     * resolved. No return value. Ground-truthed via FUN_8c023b18 ->
     * FUN_8c0339e4. No such camera-tracking system exists on this port,
     * so pop the value (previous stub popped nothing — same bug class
     * as API[397] etc.). */
    /* 2026-07-25: IMPLEMENTED as the blend half of the pair. The DC
     * smooths its camera's +0x118/+0x11c toward the target API[150]
     * stashed; this port's Camera is a plain look-at, so the equivalent
     * is to ease `target[]` toward the stashed point.
     *
     * The DC scales the popped rate by a fixed constant (DAT_8c023b44)
     * that was not read out, and its blend is magnitude-threshold-gated
     * across two branches that were not decoded. So the rate is used
     * directly as a per-call blend factor, clamped to [0,1] -- the same
     * shape of easing, not a claim to reproduce the DC's exact curve.
     * Does nothing until API[150] has actually set a target, so a stray
     * call cannot drag the camera to the origin. */
    float rate = asb_pop_float(s);

    if (!g_cam_track_valid) return;
    Camera *cam = camera_get_active();
    if (!cam) return;

    if (rate < 0.0f) rate = 0.0f;
    if (rate > 1.0f) rate = 1.0f;
    for (int i = 0; i < 3; i++)
        cam->target[i] += (g_cam_track_target[i] - cam->target[i]) * rate;
}

static void api_152(asb_script_t *s)   /* [152] FUN_8c023b50  init_object_ground_shadow_quad */
{
    /* DC: pops 4 floats then 1 int (5 total), forwards to FUN_8c03eefc --
     * re-traced 2026-07-17 with fresh context (was left "genuinely
     * murky" in an earlier pass). Given a type index into `_DAT_8c24dab8`,
     * it: (1) walks the type's own mesh vertex array (via a pointer at
     * that record's `+8`) to compute its XZ bounding box (min/max x,z);
     * (2) allocates a new sub-record at the type's `+0x48` offset --
     * immediately adjacent to the `+0x4c` LOD-chain header `API[54]`/
     * `init_object_lod_chain` allocates -- holding 4 corner positions
     * (interleaving the min/max XZ bounds into a rectangle, one of the
     * popped floats used as a fixed Y height for all 4) plus a small
     * generated index buffer (24 shorts, built via bit-twiddling that
     * matches a quad/fan topology); (3) stores the last popped value as
     * a 16-bit field at the record's `+0x1a` offset (plausibly a color/
     * alpha). This reads as "auto-fit a flat quad to this object type's
     * own footprint, at a given height and tint" -- and its immediate
     * table neighbor, `API[153]`/`set_cheap_shadow_mode` (already
     * labeled), makes a ground-shadow-decal generator a well-grounded,
     * not just plausible, reading: this is very likely the actual
     * "cheap shadow" quad `API[153]`'s mode flag controls. Not confirmed
     * with total certainty (no string literal directly names it).
     * Ground-truthed via FUN_8c023b50/FUN_8c03eefc. No object-type/
     * shadow system exists on this port; pop the correct shape (previous
     * stub popped nothing — same bug class as API[397] etc.). */
    asb_pop_float(s); asb_pop_float(s); asb_pop_float(s); asb_pop_float(s);
    asb_pop_int(s);
}

static void api_153(asb_script_t *s)   /* [153] FUN_8c023bb0  set_cheap_shadow_mode */
{
    /* DC: pops 1 float and forwards a scaled value to the real named SDK
     * call r10_libkamui2_a__kmSetCheapShadowMode (cheap/simplified shadow
     * rendering toggle). Ground-truthed via FUN_8c023bb0 (todo.md's "Deep
     * re-pass 9" find). This port's renderer has no shadow-rendering
     * system at all (see kamui2.c), so there's nothing to call — pop the
     * float to keep the stack balanced (previous stub popped nothing —
     * same bug class as API[397] etc.). */
    asb_pop_float(s);
}

static void api_154(asb_script_t *s)   /* [154] FUN_8c023be4  set_hud_subrecord_field_0xe (tentative) */
{
    /* DC: pops (short value, obj handle), and if the object's
     * `obj+0x1b8` sub-record pointer is non-null, writes the popped
     * `u16` into `sub_record+0xe` -- the sibling field to `API[155]`
     * below, which writes a byte into `sub_record+0xc` of the exact
     * same HUD/marker-adjacent sub-record (allocated in `FUN_8c09934a`,
     * per this project's earlier tracing). 54 real corpus call sites
     * across 52 different scripts. Ground-truthed via FUN_8c023be4.
     * This port's `GameObject` doesn't model that DC-only sub-record,
     * so pop the 2 values to keep the stack balanced (previous stub
     * popped nothing — same bug class as API[397] etc.). */
    asb_pop_int(s); asb_pop_int(s);
}

static void api_155(asb_script_t *s)   /* [155] FUN_8c023c1c  set_hud_marker_subrecord_field(value, obj) (tentative) */
{
    /* DC: pops (byte value, obj handle), and if the object's obj+0x1b8
     * sub-record pointer is non-null, writes the byte into
     * sub_record+0xc. Ground-truthed via FUN_8c023c1c. This port's
     * GameObject doesn't model that DC-only sub-record (same one seen
     * allocated in FUN_8c09934a, tied to a HUD/marker-adjacent object per
     * todo.md), so pop the 2 values to keep the stack balanced (previous
     * stub popped nothing — same bug class as API[397] etc.). */
    asb_pop_int(s);
    asb_pop_int(s);
}

static void api_156(asb_script_t *s)   /* [156] FUN_8c023c54  set_global_8c148cb0 (tentative, low confidence) */
{
    /* DC: pops 1 int, stores it verbatim into a trivial global
     * (DAT_8c148cb0) with no traced reader. Ground-truthed via
     * FUN_8c023c54. Pop to keep the stack balanced (previous stub popped
     * nothing — same bug class as API[397] etc.); nothing to store it
     * into since no consumer of that global has been found. */
    asb_pop_int(s);
}

static void api_157(asb_script_t *s)   /* [157] FUN_8c023c6e  pop_ref_push_null */
{
    asb_pop_ref(s);
    asb_push_int(s, 0);
}

static void api_158(asb_script_t *s)   /* [158] FUN_8c023c9c  pop_ref_push_zero (confirmed) */
{
    /* DC: near-no-op — pops and discards 1 ref, always pushes 0.
     * Ground-truthed via FUN_8c023c9c. */
    asb_pop_ref(s);
    asb_push_int(s, 0);
}

static void api_159(asb_script_t *s)   /* [159] FUN_8c022b04  noop_159 (confirmed) */
{
    /* DC: confirmed genuine no-op (empty function body, no params).
     * Ground-truthed via FUN_8c022b04 — correct shape already. */
    (void)s;
}

/* Find a loaded script by name, loading it from the mounted archive if it is
 * not in the pool yet. Returns its manager index, or -1.
 *
 * Extracted from API[160] so the spawn path can use the same lookup: on the
 * DC, FUN_8c09934a loads a spawned object's own type scripts through
 * FUN_8c0ceab8 rather than through the script-facing load_script, but both
 * end at the same "resolve <name>.asb in the archive and instantiate it".
 * Keeping one implementation here means the two cannot drift.
 *
 * Index 0 is returned like any other -- unlike API[160], which refuses it
 * because 0 collides with fire_event's "dispatch to self" sentinel. That
 * sentinel is a property of the *script-facing* handle, not of the pool, and
 * an object's linked_scripts array is read directly rather than pushed to a
 * script, so the restriction does not apply there. */
/* Load a FRESH instance of a script, even if one is already in the pool.
 *
 * The DC splits this in two: one parsed "template" per script (32 max) that
 * instances share, and up to 128 instances that each carry their own PC and
 * variables. This pool has no such split, so a separate instance means a
 * separate full load -- more memory than the DC uses, same semantics.
 *
 * The semantics are what matter. Sharing one instance between several objects
 * is not a small divergence: S22_GS spawns 41 props whose type names
 * DSO_Gas_Bike2, and dispatching the spawn event to one shared instance 41
 * times resets its PC 41 times mid-run. Measured: 11,795,977 executed
 * CALL_API in 14 seconds against 423 with the dispatch disabled. That is the
 * concrete cost of the shortcut, and it is why this exists.
 *
 * Falls back to the shared instance when the pool is full, which keeps a
 * crowded level running (wrongly, but running) instead of dropping scripts. */
int asb_load_script_instance(const char *name)
{
    if (!name || !name[0] || !g_asb_manager) return -1;

    char search[300];
    snprintf(search, sizeof(search), "%s.ASB", name);
    if (!game_ahf_find_entry(search)) return -1;

    /* One-shot high-water report, so "does the pool actually fill up" is a
     * measurement rather than a guess. */
    {   static int hi = 0;
        if (g_asb_manager->count > hi) {
            hi = g_asb_manager->count;
            if (hi % 16 == 0 || hi >= ASB_MAX_SCRIPTS - 8)
                fprintf(stderr, "[asb] script pool high-water: %d/%d\n", hi, ASB_MAX_SCRIPTS);
        }
    }
    if (g_asb_manager->count >= ASB_MAX_SCRIPTS) {
        static int warned = 0;
        if (!warned++)
            fprintf(stderr, "[asb] script pool full (%d) -- further props share "
                    "one instance, which the DC does not do\n", ASB_MAX_SCRIPTS);
        return asb_load_script_by_name(name);
    }

    const uint8_t *data = (const uint8_t *)game_ahf_entry_data();
    int size = game_ahf_entry_size();
    if (!data || size <= 0) return -1;
    if (!asb_manager_load(g_asb_manager, data, (size_t)size, search)) return -1;
    return g_asb_manager->count - 1;
}

int asb_load_script_by_name(const char *name)
{
    if (!name || !name[0] || !g_asb_manager) return -1;

    for (int i = 0; i < g_asb_manager->count; i++) {
        asb_script_t *sc = g_asb_manager->scripts[i];
        if (sc && asb_script_name_is(sc->name, name)) return i;
    }

    char search[300];
    snprintf(search, sizeof(search), "%s.ASB", name);
    if (!game_ahf_find_entry(search)) return -1;

    const uint8_t *data = (const uint8_t *)game_ahf_entry_data();
    int size = game_ahf_entry_size();
    if (!data || size <= 0) return -1;
    if (!asb_manager_load(g_asb_manager, data, (size_t)size, search)) return -1;
    return g_asb_manager->count - 1;
}

static void api_160(asb_script_t *s)   /* [160] FUN_8c023cc0  load_script */
{
    /* DC: pops a name ref, calls FUN_8c0ceab8(name) -- the real "spawn a
     * new ASB script instance by name" entry point, found this session
     * while sweeping this project's generic file-open primitive's
     * callers ("HeadHunter\script\<name>.???"/"ScriptList.c"/
     * "MAX_SCRIPTS"/"MAX_SCRIPT_TEMPLATES" error strings) -- and pushes
     * the resulting handle. FUN_8c0ceab8 builds/caches a shared
     * "template" (compiled-script cache, capped at 0x20/32,
     * "Too many script templates") and always a fresh per-call
     * "instance" (capped at 0x80/128, "Too many scripts") which it
     * appends onto DAT_8c151d3c/&DAT_8c295eac -- the exact global
     * "every registered script" array this file's own api_162/fire_event
     * (target -4) and the many "broadcast to every running script"
     * findings elsewhere in todo.md already treat as ground truth,
     * without ever having found where an entry in it actually comes
     * from. Confirmed real, central usage: 30 real corpus call sites
     * across 28 scripts, including HEADHUNTER.ASB (the master/boot
     * script) loading "MainMenu"/"NewGame"/"5060hz" by name -- i.e. this
     * is how the game's own top-level script bootstraps every other
     * script, closing a real, previously-unexplained gap in this port's
     * own ASB architecture understanding. No script-template/instance
     * system exists on this port (this port's own asb_manager_t loads
     * every script upfront by scanning the level AHF, not on demand by
     * name), so push a placeholder handle. Ground-truthed via
     * FUN_8c023cc0/FUN_8c0ceab8/FUN_8c0ce51a.
     *
     * 2026-07-24 correction: the placeholder was `0`, and that's a real
     * bug, not a harmless "null handle." Corpus-wide, **every single one
     * of the 30 real call sites** follows the exact same template:
     * store the returned handle into a local, then immediately call
     * `API[162]`/`fire_event(handle, 1, ...)` on it -- "load a script,
     * then fire its init event." But `fire_event`'s own `target==0` case
     * means "dispatch to the CALLING script itself" (`API[162]`'s
     * comment above, matching the real DC's `FUN_8c023d80`). Since this
     * stub always returns `0`, every one of those 30 real
     * `load_script`-then-`fire_event` sequences -- including
     * `HEADHUNTER.ASB`, the master boot script itself -- ends up firing
     * its "init" event on **itself** instead of on the script it just
     * (failed to) load. Traced this as the root cause of a live,
     * observable bug: `S37_39_MALL_STAIRS.ASB` has one such call whose
     * event handler (event 13) loops back into calling `fire_event`
     * again, producing the `[asb] runaway loop -- forcing yield` this
     * project's own `todo.md` already root-caused structurally (the
     * shared `asb_script_t::pc` field getting clobbered by a self-
     * dispatch, see that row) -- but the reason it's `target==0` (self)
     * in the first place, rather than a real distinct child-script
     * handle, is this placeholder value colliding with `fire_event`'s
     * own sentinel. **Fixed** by returning a value outside every one of
     * `fire_event`'s special cases (`0`/`-1`/`-2`/`-3`/`-4`) and outside
     * any valid `[0, script_count)` array index, so the same
     * unconditional `fire_event(handle, ...)` idiom now safely no-ops
     * (matches the honest "not implemented" intent) instead of
     * accidentally self-dispatching.
     *
     * 2026-07-29: IMPLEMENTED. Two things changed to make this safe. The
     * VM-reentrancy fix in the same day's `asb_vm.c` work means a genuine
     * self-dispatch no longer skips the target handler's first
     * instruction, so returning a *real* handle here can no longer
     * resurrect the runaway-loop class of bug the `-1000` placeholder was
     * papering over. And `api_162`/fire_event's `target >= 0 && target <
     * count` case is a plain index into `asb_manager_t::scripts[]`, which
     * is exactly the handle shape this can now return.
     *
     * How resolution works on this port, and how it differs from the DC:
     * the DC loads a script on demand by name, building a cached template
     * plus a fresh instance per call. This port's `asb_manager_t` instead
     * scans the open AHF once and loads *every* `.ASB` in it upfront
     * (`level_reload_scripts()`), so the overwhelmingly common case is
     * that the requested script is already loaded and just needs to be
     * found. Hence: look it up by name first, and only fall back to
     * loading it from the archive if it isn't there. That also avoids
     * creating a duplicate instance of a script the global scheduler is
     * already executing -- which the DC's per-call-instance model wants
     * but this port's "one manager, all scripts" model does not.
     *
     * Known limit, worth stating rather than discovering later: names are
     * resolved against the *currently open* archive only. `HEADHUNTER.ASB`
     * asks for "MainMenu"/"NewGame"/"5060hz", which live in other AHFs, so
     * those specific three still won't resolve until archive switching is
     * driven from script. The 27 other calling archives ask for scripts
     * that are far more likely to be siblings in the same AHF. */
    const char *name = asb_pop_str(s);
    if (!name || !name[0] || !g_asb_manager) {
        asb_push_int(s, -1000);
        return;
    }

    int idx = -1;
    for (int i = 0; i < g_asb_manager->count; i++) {
        asb_script_t *sc = g_asb_manager->scripts[i];
        if (sc && asb_script_name_is(sc->name, name)) { idx = i; break; }
    }

    if (idx < 0) {
        char search[300];
        snprintf(search, sizeof(search), "%s.ASB", name);
        if (game_ahf_find_entry(search)) {
            const uint8_t *data = (const uint8_t *)game_ahf_entry_data();
            int size = game_ahf_entry_size();
            if (data && size > 0 &&
                asb_manager_load(g_asb_manager, data, (size_t)size, search))
                idx = g_asb_manager->count - 1;
        }
    }

    if (idx < 0) {
        fprintf(stderr, "[asb] load_script: '%s' not found in the open archive\n", name);
        asb_push_int(s, -1000);
        return;
    }

    /* Index 0 is unreachable as a fire_event target -- that value is the
       "dispatch to the calling script" sentinel. Rather than hand back a
       handle that would silently self-dispatch (the exact bug the -1000
       placeholder was introduced to avoid), degrade to the old behaviour
       and say so. Not seen in practice; the guard is here so that if it
       ever happens it is loud instead of subtly wrong. */
    if (idx == 0) {
        fprintf(stderr, "[asb] load_script: '%s' is at manager index 0, which "
                        "collides with fire_event's self sentinel — returning -1000\n", name);
        asb_push_int(s, -1000);
        return;
    }

    fprintf(stderr, "[asb] load_script: '%s' -> handle %d ('%s')\n",
            name, idx, g_asb_manager->scripts[idx]->name);
    asb_push_int(s, idx);
}

static void api_161(asb_script_t *s)   /* [161] FUN_8c023d48  set_script_slot_neg3_and_fire (confirmed) */
{
    /* DC: pops a value, stores it into the "-3" current-script slot
     * (DAT_8c151de4), then immediately self-fires event 4 at that same
     * slot. Ground-truthed via FUN_8c023d48 while fixing API[162] below —
     * see the "api_162 over-broadcasts" finding in todo.md. */
    int slot = asb_pop_int(s);
    g_asb_current_script_neg3 = slot;
    if (g_asb_manager && slot >= 0 && slot < g_asb_manager->count)
        asb_script_dispatch(g_asb_manager->scripts[slot], 4, 0, 0);
}

/* The "-2" dispatch slot: the level's own main script. See the comment at
 * g_asb_current_script_neg1 for the DC ground truth (FUN_8c0cec74). The DC
 * matches a full path string it built itself; this port has no such string,
 * so it matches the script whose name is the level base name, with or
 * without a ".ASB" suffix. Re-resolved whenever the level changes, cached
 * otherwise. Returns -1 when no such script is loaded. */
static int asb_level_script_slot(void)
{
    static char cached_level[128] = "";
    static int  cached_slot       = -1;

    char level[128];
    if (!g_asb_manager || !asb_level_base(level, sizeof(level))) return -1;
    if (cached_slot >= 0 && strcasecmp(cached_level, level) == 0 &&
        cached_slot < g_asb_manager->count)
        return cached_slot;

    cached_slot = -1;
    snprintf(cached_level, sizeof(cached_level), "%s", level);
    for (int i = 0; i < g_asb_manager->count; i++) {
        const char *n = g_asb_manager->scripts[i] ? g_asb_manager->scripts[i]->name : NULL;
        if (!n) continue;
        if (strcasecmp(n, level) == 0) { cached_slot = i; break; }
        size_t nl = strlen(n), ll = strlen(level);
        if (nl == ll + 4 && strncasecmp(n, level, ll) == 0 &&
            strcasecmp(n + ll, ".ASB") == 0) { cached_slot = i; break; }
    }
    return cached_slot;
}

/* ------------------------------------------------------------------ */
/* Hero scripted actions and their completion event (ASB event 0x0f)   */
/* ------------------------------------------------------------------ */
/* Ground truth (2026-08-07). Seven API handlers — [246] [248] [249] [250]
 * [251] [252] [253] — are not subtitle variants (the label they carried
 * here until now, see each stub's own corrected comment). They all call
 * FUN_8c10b000(ctx, pos_a, pos_b, obj, angle_rad, script, scheme, mode,
 * duration) with ctx = 0x8c2e1a14, the confirmed player context. That
 * function takes the hero away from player control and drives a canned
 * move, recording on the context:
 *
 *   +0x35c = the target object handle      +0x36c = the CALLING SCRIPT
 *   +0x370 = the input scheme to restore   +0x2f8 = mode (0..5)
 *   +0x378 = duration                      +0x194 = 0x31..0x36 per mode
 *   +0x198 = 6                             (the "engine drives the hero" state)
 *
 * Input is locked for the duration by FUN_8c08e704(0) (scheme 0 = nothing
 * bound). When the move finishes, the master per-frame player tick
 * FUN_8c103168 — a ~31 KB function Ghidra never turned into a Function, so
 * it is absent from ghidra_output/ entirely — runs, at 0x8c108b70:
 *
 *   if (ctx[0x36c]) FUN_8c0dc278(ctx[0x36c], 0x0f, ctx[0x35c], 0);
 *   FUN_8c08e704(ctx[0x370]);          // hand control back
 *   ctx[0x35c] = 0;
 *
 * i.e. ASB event 0x0f = "the hero action you asked for has finished",
 * delivered to the requesting script alone (not broadcast), arg0 = the
 * object the hero was sent to. 54 handlers across 50 unique corpus
 * scripts wait on it; without it they wait forever.
 *
 * The angle argument is in DEGREES (multiplied by 0.017453292 = pi/180
 * before use) and -99999.0f is the sentinel HERO_ANGLE_ANY — a name the
 * ROM states outright in the error string at 0x8c132e60, "You cannot use
 * HERO_ANGLE_ANY on ladders, please use a valid angle." The script corpus
 * pushes the very same literal (0xc7c34f80) at these call sites, so the
 * constant is confirmed from both sides.
 *
 * PORT APPROXIMATION, deliberately not a claim of fidelity: this port has
 * no hero action state machine, so the move itself is not performed. What
 * is reproduced is the completion callback, because that is what unblocks
 * the waiting scripts. It fires after `frames` frames — the script's own
 * duration argument where one is passed, otherwise 1 — rather than when a
 * real animation reaches its target frame. Deferring by at least one frame
 * is also the safeguard against a handler that immediately starts the next
 * action re-entering the VM within the same frame (see todo.md's
 * MALL_STAIRS runaway-loop entry). */
#define ASB_HERO_ACTION_MAX 16

typedef struct {
    asb_script_t *script;
    int32_t       obj;
    int           frames;
} asb_hero_action_t;

static asb_hero_action_t g_hero_actions[ASB_HERO_ACTION_MAX];

/* Registers a pending completion. A second action from the same script
 * replaces the first, mirroring the DC's single ctx+0x36c slot: there is
 * exactly one hero, so there can be exactly one action in flight per
 * requester. */
static void asb_hero_action_begin(asb_script_t *s, int32_t obj, int frames)
{
    if (!s) return;
    if (frames < 1) frames = 1;

    int free_slot = -1;
    for (int i = 0; i < ASB_HERO_ACTION_MAX; i++) {
        if (g_hero_actions[i].script == s) { free_slot = i; break; }
        if (!g_hero_actions[i].script && free_slot < 0) free_slot = i;
    }
    if (free_slot < 0) return;   /* table full: drop, never overwrite a stranger */

    g_hero_actions[free_slot].script = s;
    g_hero_actions[free_slot].obj    = obj;
    g_hero_actions[free_slot].frames = frames;
}

/* Drained once per frame from asb_manager_execute_all(), before the scripts
 * run, so a handler started by event 0x0f gets to execute the same frame. */
void asb_hero_action_tick(void)
{
    for (int i = 0; i < ASB_HERO_ACTION_MAX; i++) {
        asb_hero_action_t *a = &g_hero_actions[i];
        if (!a->script) continue;
        if (--a->frames > 0) continue;
        asb_script_t *s = a->script;
        int32_t obj = a->obj;
        a->script = NULL;
        int handled = asb_script_dispatch(s, 0x0f, (uint32_t)obj, 0);
        printf("[asb] hero_action done: event 0x0f -> '%s' obj=%d%s\n",
               s->name ? s->name : "?", obj, handled ? "" : " (no handler)");
    }
}

void asb_hero_action_reset(void)
{
    memset(g_hero_actions, 0, sizeof(g_hero_actions));
}

static void api_162(asb_script_t *s)   /* [162] FUN_8c023d80  fire_event */
{
    /* DC: fire_event(target, event_type, arg0, arg1). target selects the
     * destination script pointer (ground-truthed via FUN_8c023d80):
     *   -1  -> the "-1" current-script slot (set by API[163])
     *   -2  -> the LEVEL'S OWN MAIN SCRIPT (DAT_8c151de8, set once per
     *          level by FUN_8c0cec74 — found 2026-08-07, previously
     *          recorded here as "setter never identified")
     *   -3  -> the "-3" current-script slot (set by API[161] above)
     *    0  -> the calling script itself (self-notify)
     *   -4  -> the only real broadcast: every running level script
     *  else -> used directly as a script slot index (matches the
     *          GameObject.linked_scripts[]/API[164] convention)
     * Previously every negative target was treated as a broadcast via
     * asb_manager_dispatch_all — wrong for -1/-2/-3, which should each
     * notify one specific script, not every running one. */
    int arg1       = asb_pop_int(s);
    int arg0       = asb_pop_int(s);
    int event_type = asb_pop_int(s);
    int target     = asb_pop_int(s);

    if (!g_asb_manager) return;

    if (target == -1) {
        if (g_asb_current_script_neg1 >= 0 && g_asb_current_script_neg1 < g_asb_manager->count)
            asb_script_dispatch(g_asb_manager->scripts[g_asb_current_script_neg1],
                                (uint32_t)event_type, (uint32_t)arg0, (uint32_t)arg1);
    } else if (target == -2) {
        int slot = asb_level_script_slot();
        if (slot >= 0)
            asb_script_dispatch(g_asb_manager->scripts[slot],
                                (uint32_t)event_type, (uint32_t)arg0, (uint32_t)arg1);
    } else if (target == -3) {
        if (g_asb_current_script_neg3 >= 0 && g_asb_current_script_neg3 < g_asb_manager->count)
            asb_script_dispatch(g_asb_manager->scripts[g_asb_current_script_neg3],
                                (uint32_t)event_type, (uint32_t)arg0, (uint32_t)arg1);
    } else if (target == 0) {
        asb_script_dispatch(s, (uint32_t)event_type, (uint32_t)arg0, (uint32_t)arg1);
    } else if (target == -4) {
        asb_manager_dispatch_all(g_asb_manager, (uint32_t)event_type,
                                 (uint32_t)arg0, (uint32_t)arg1);
    } else if (target >= 0 && target < g_asb_manager->count) {
        asb_script_dispatch(g_asb_manager->scripts[target],
                            (uint32_t)event_type, (uint32_t)arg0, (uint32_t)arg1);
    }
}

static void api_163(asb_script_t *s)   /* [163] FUN_8c023e74  set_current_script */
{
    /* DC: pops a value; 0 means "register the calling script itself" into
     * the "-1" current-script slot (the common self-registration case), a
     * non-zero value is used as an explicit override slot instead.
     * Ground-truthed via FUN_8c023e74. */
    int arg = asb_pop_int(s);
    if (arg != 0) {
        g_asb_current_script_neg1 = arg;
    } else if (g_asb_manager) {
        for (int i = 0; i < g_asb_manager->count; i++) {
            if (g_asb_manager->scripts[i] == s) {
                g_asb_current_script_neg1 = i;
                break;
            }
        }
    }
}

static void api_164(asb_script_t *s)   /* [164] FUN_8c023ea8  get_first_linked_script */
{
    int handle = asb_pop_int(s);
    GameObject *obj = asb_resolve_obj(handle);
    if (obj && obj->linked_script_count > 0) {
        asb_push_int(s, obj->linked_scripts[0]);
        return;
    }

    /* No linked script. Returning 0 here -- which is what the DC's
     * FUN_8c023ea8 does when the popped handle is 0, and what this used to do
     * unconditionally -- collides with fire_event's "target == 0 means the
     * calling script" sentinel, so "this object has no script" silently became
     * "notify myself". Same collision class as api_160's -1000 placeholder;
     * reuse that value, which is outside every sentinel and every valid script
     * index, so fire_event no-ops instead.
     *
     * The DC never reaches this state: it pushes obj+0x18c verbatim, and there
     * that field really holds a linked script. This port does not link scripts
     * to objects yet, so it is 0 for every object.
     *
     * Measured cost of getting this wrong: LICENCE_B04's event-30 handler ends
     * in fire_event(this_result, 30, ...). With 0 it re-dispatched event 30 to
     * itself every frame, re-running the whole room load ~356 times in 15 s
     * (AGD, collision, action points, cameras) and spawning a fresh object set
     * each pass -- the observed 2848 DSO_BARREL_BLUE.AOB reloads, and objman
     * handles climbing 13, 23, 33, ... one decade per pass.
     *
     * API[164] has exactly one call site in the whole 297-script corpus, and it
     * is that one, so the blast radius of this deviation is a single script. */
    asb_push_int(s, -1000);
}

static void api_165(asb_script_t *s)   /* [165] FUN_8c023ee4  set_pooled_effect_param (tentative) */
{
    /* DC: pops 1 int and writes it directly to `DAT_8c14b428` --
     * confirmed part of the same pooled line/trail/marker effect
     * system `API[166]`/`[167]`/`[168]` above already ground-truthed:
     * this exact field is reset to `0` by that pool's own init
     * function (`FUN_8c071c98`). Also saved/restored across a scene-
     * transition-like save/restore pair (`FUN_8c08a434`/`FUN_8c08a948`,
     * swapping with `_DAT_8c24449c`) matching the same "preserve this
     * system's state across a mode/scene switch" idiom already
     * confirmed for other systems in this project (e.g. `API[477]`'s
     * `DAT_8c243d70` save/restore). Exact per-field role within the
     * pool (a count override? default duration/width?) not confirmed.
     * 64 real corpus call sites across 62 scripts. Ground-truthed via
     * FUN_8c023ee4/FUN_8c071c98/FUN_8c08a434/FUN_8c08a948; see API[167]
     * above for the shared pool writeup. No such effect pool exists on
     * this port, so pop shape was already correct (label-only fix). */
    asb_pop_int(s);
}

static void api_166(asb_script_t *s)   /* [166] FUN_8c023f04  add_pooled_effect_colored (tentative) */
{
    /* DC: pops (r,g,b bytes packed into an RGB int, then 4 floats --
     * 2 points/vectors) and forwards to **FUN_8c071c24** -- confirmed
     * as another entry point into the exact same pooled line/trail/
     * marker visual-effect system `API[167]`/`add_pooled_effect` and
     * `API[168]`/`remove_pooled_effect` above already ground-truthed
     * (identical globals: `DAT_8c14b430`/`_434`/`_438`-`_450`). This
     * variant stages the 2 points + the popped RGB color into fixed
     * globals, sets a "pending add" flag (`DAT_8c14b450=1`), then
     * calls `FUN_8c071d88(9)` (expanding the staged fields into the
     * same 9-float record shape `API[167]` builds directly) followed
     * by `FUN_8c071a18` (the confirmed per-frame pool tick). Reads as
     * the **explicit-color** sibling of `API[167]`'s default-grey add
     * call. Unlike `API[167]`, this wrapper doesn't capture/push a
     * returned handle -- either the handle isn't exposed on this path,
     * or it's discarded by design (e.g. a fire-and-forget colored
     * marker that doesn't need later removal). 76 real corpus call
     * sites across 63 scripts. Ground-truthed via FUN_8c023f04/
     * FUN_8c071c24/FUN_8c071d88; see API[167] above for the shared
     * pool writeup. No such effect pool exists on this port, so pop
     * shape was already correct (label-only fix). */
    asb_pop_int(s);
    asb_pop_int(s);
    asb_pop_int(s);
    asb_pop_float(s);
    asb_pop_float(s);
    asb_pop_float(s);
    asb_pop_float(s);
}

static void api_167(asb_script_t *s)   /* [167] add_pooled_effect(9 floats) -> handle (tentative) — FUN_8c023f9c -> FUN_8c071af8 */
{
    /* DC: pops 9 floats, packs them into a 0x28-byte record, forwards it
     * to FUN_8c071af8 — the **add/enqueue** call for a confirmed generic
     * pooled-record system (max 100 concurrent entries, `DAT_8c14b430`
     * live count, `DAT_8c14b434` monotonic ID counter returned as the
     * handle). Sibling functions establish the full picture: `FUN_8c071
     * c98` inits the pool with a default colour `0xa0a0a0` (light grey)
     * and 2 auxiliary tables (30 and 129 entries); `FUN_8c071a18` ticks
     * every live entry per-frame; `FUN_8c071a00` is an "is pool non-
     * empty" check; `API[168]`/`remove_pooled_effect` below is the
     * remove call. 9 floats (plausibly 2 points + a colour, or similar)
     * and a default grey colour read as a generic **line/trail/marker
     * visual-effect pool** (candidates: bullet tracers, debug/gizmo
     * lines) — not confirmed by any string, hence tentative. Pushes 1
     * int result. Ground-truthed via FUN_8c023f9c -> FUN_8c071af8 ->
     * FUN_8c071c98/FUN_8c071a18/FUN_8c071a00. Pop the 9 values and push
     * a 0 sentinel (previous stub did neither — same bug class as
     * API[397] etc.); no such pool exists on this port. */
    for (int i = 0; i < 9; i++) asb_pop_float(s);
    asb_push_int(s, 0);
}

static void api_168(asb_script_t *s)   /* [168] remove_pooled_effect(handle) (tentative) — FUN_8c024038 -> FUN_8c071b78 */
{
    /* DC: pops 1 int (handle), forwards it to FUN_8c071b78 — the
     * **remove** call for the same pooled-record system `API[167]`/
     * `add_pooled_effect` enqueues into: finds the entry whose stored
     * handle/ID matches, shifts every later entry down to fill the gap
     * (compacting both the record array and its parallel ID array), and
     * decrements the live count. No return value. Ground-truthed via
     * FUN_8c024038 -> FUN_8c071b78. Pop the value (previous stub popped
     * nothing — same bug class as API[397] etc.); no such pool exists
     * on this port. */
    asb_pop_int(s);
}

static void api_169(asb_script_t *s)   /* [169] FUN_8c02418c  init_enemy_system */
{
    /* DC: pops 1 int (max enemy count), forwards to FUN_8c056c4c --
     * unambiguously the real "Enemy_InitializeSystem" (matches this
     * project's own already-recovered DC source error strings, "Too
     * many enemies! Allocate more enemies with Enemy_InitializeSystem"/
     * "No free enemy position. Increase number of enemies allocated in
     * Enemy_InitializeSystem!"). Allocates the confirmed main enemy
     * table (DAT_8c14b0bc, 0x4d3c-byte stride) plus the per-enemy
     * "already-claimed-by" array (enemy+0x4bc8, the stun-recovery
     * arbitration table this project separately ground-truthed) sized
     * to the same count, sets the confirmed max-capacity global
     * (DAT_8c14b0c8) and zeroes the live-count global (DAT_8c14b0cc).
     * Also arms _DAT_8c2355a8 -- the exact one-shot "roster just went
     * empty" gate this project's adaptive-music investigation already
     * found (todo.md's "Streaming ambient / music loops" row) -- i.e.
     * a real, confirmed cross-reference between 2 separate findings,
     * not a coincidence. 38 real corpus call sites across 38 different
     * scripts, confirming this is real, central, heavily-used level-
     * init machinery, not an edge case. No enemy-roster system exists
     * on this port, so pop the value to keep the stack balanced
     * (previous stub already had the correct 1-int pop shape). Ground-
     * truthed via FUN_8c02418c/FUN_8c056c4c. */
    asb_pop_int(s);
}

static void api_170(asb_script_t *s)   /* [170] FUN_8c0241aa  reset_all_enemies_and_alert -- was "scene_advance" */
{
    /* CORRECTED 2026-08-19 (todo.md (258)).  The label was
     * "scene_advance" and carried no comment at all -- nothing tied it to
     * the scene system except the word itself.  Reading the target says
     * otherwise.
     *
     * FUN_8c0241aa forwards to FUN_8c0570b4, which:
     *   1. loops `DAT_8c14b0cc` records of stride **0x4d3c** at
     *      `DAT_8c14b0bc`, calling FUN_8c056dd8 on each and setting its
     *      first field to 1.  That stride and those field offsets are the
     *      enemy record this project already mapped: FUN_8c056dd8 clears
     *      `+0x114` (the confirmed enemy flag mailbox), `+0x4c34`,
     *      `+0x4c8c`, `+0x4b60[0..3]`, and reseeds `+0x4cb4` from the
     *      type descriptor at `+0x18`.
     *   2. calls FUN_8c06f50c, which walks the room list, tests flag bank
     *      **0xbe** (the confirmed room flag bank) against each room's
     *      `+0x43c`, and tears down the ones that fail -- the same room
     *      bookkeeping the enemy-respawn work covers.
     *   3. sets `_DAT_8c235594 = 0` -- the confirmed **global alert
     *      level** -- plus six more counters, and raises `DAT_8c14b0ec`.
     *
     * So this resets every loaded enemy, clears the room registry and
     * drops the alert level: `reset_all_enemies_and_alert`.  Nothing in
     * it advances a scene.
     *
     * NOT wired: this port has no enemy record, no room registry and no
     * global alert level to reset -- `src/object.c`'s GameObject carries
     * none of those fields.  Correct empty shape already; the value of
     * this pass is the name, not an implementation. */
    (void)s;
}

static void api_171(asb_script_t *s)   /* [171] FUN_8c0241cc  reset_enemy */
{
    /* DC: pops 1 ref (enemy_ptr), calls the large enemy-record field-reset
     * routine (FUN_8c056dd8), then sets a flag byte at enemy_ptr+0
     * (*enemy_ptr = 1). Ground-truthed via FUN_8c0241cc. No per-enemy AI
     * record is modeled on this port, so pop the ref to keep the stack
     * balanced (previous stub popped nothing — same bug class as
     * API[397] etc.). */
    asb_pop_ref(s);
}

static void api_172(asb_script_t *s)   /* [172] FUN_8c024060  create_enemy_profile -- was mislabeled "find_scene_object" */
{
    /* CORRECTED 2026-07-31. This was implemented as a case-insensitive
     * substring search over every ObjectManager slot, returning the first
     * name match. Nothing about the DC function supports that.
     *
     * `FUN_8c024060` forwards to **FUN_8c06bf28**, which allocates the next
     * slot of a fixed pool -- `DAT_8c14b3e8 * 0x8644 + _DAT_8c235734`, count
     * `DAT_8c14b3e8`, capacity `DAT_8c14b3e4` -- and hard-errors through
     * FUN_8c04ca44 with the embedded literal **"Not enough enemy profiles
     * allocated"** when the pool is full. It then initialises the record:
     * the name goes in via FUN_8c06c05c, `+0x24` takes one popped int,
     * `+0x22`/`+0x58` branch on another (`== 5` is special-cased), `+0x23`
     * gets that value minus one, `+0x34` is seeded to 100, and a run of
     * u16 counters at `+0x28`..`+0x30` are zeroed. The record pointer is
     * pushed back to the script.
     *
     * Its own table neighbour settles the reading: `API[173]` is
     * `spawn_enemy` (FUN_8c0571f4). 172 creates the profile, 173 spawns
     * from it.
     *
     * Argument mapping read off the SH-4, since the stack-push of the first
     * popped value shifts every later displacement by 4 and the decompiled
     * form hides it: r4 = the name (pushed first by the script), r5/r6/r7 =
     * the next three popped values, and the first popped value goes on the
     * stack as a fifth argument. The corpus shape agrees exactly --
     * `ADDR_B <string>; PUSH_INT x4; CALL_API 172` at all 120 sites, with the
     * last-pushed int literal 0 at 116 of them. (The "78 / 75" figures that
     * stood here until 2026-08-15 predate the fix to the 50-archive-short
     * asset list; same shape, larger corpus.)
     *
     * The 4th pushed int is the enemy's **weapon**, established 2026-08-15,
     * todo.md (248): it becomes `record+0x22` -> `aiobj+0x160`, which indexes
     * the behaviour class's own 28-byte weapon table (magazine size) and,
     * minus one, its 0x48-byte ballistics table. For the generic guard class
     * 0 the values are 0 = unarmed, 1 = Wp_Gun (8 rounds), 2 = Wp_Spas (12,
     * fires 10 pellets per shot), 3 = Wp_Mp5 (30); 5 = Wp_Gun plus the
     * `record+0x58` flag. Nothing here acts on it -- no enemy pool exists.
     *
     * IMPLEMENTED 2026-08-16: the profile pool now exists and is backed by
     * the real `.PPF` file (src/ppf_loader.c). `API[173]`/`spawn_enemy` is
     * still unimplemented -- nothing consumes a profile yet -- but the data
     * is loaded, keyed and queryable via asb_enemy_profile_get(), so the
     * ground truth in AGENTS.md's ".PPF" section is live rather than
     * documentation-only. A profile whose file is missing is still registered
     * (with ppf_loaded = 0), because the DC allocates its record from the
     * script call, not from the file's existence.
     *
     * POP ORDER, re-derived from the SH-4 on 2026-08-16 because a first
     * implementation of this handler got it shifted by one -- and the shift
     * was invisible in a build (it just produced weapon=0 everywhere and a
     * cover bias of 0.01). Two independent sources now agree:
     *
     * (a) FUN_8c024060 pops five values into its own frame and then pushes
     *     the first one, which shifts every later @(disp,r15) by 4:
     *         r4 = pop5 (the name)   r5 = pop4   r6 = pop3   r7 = pop2
     *         stack arg              = pop1
     * (b) FUN_8c06bf28 then uses them as:
     *         r5  -> if (r5 != -1) record+0x1c = r5/100.0f   (the tag-4 override)
     *         r6  -> record+0x24                             (0x8c06bf64)
     *         r7  -> record+0x22 = weapon; ==5 means +0x22 = 1 and +0x58 = 1;
     *                record+0x23 = record+0x22 - 1;
     *                record+0x54 = (r7 == 2)                 (0x8c06c008)
     *
     * and tools/api_num_args.py's corpus profile matches exactly: over the 64
     * fully-literal call sites the pushes after the name are
     *     push1 = -1 (60x) / 90 (4x)   <- pop4, the tag-4 override, and those
     *                                     four 90s are exactly the four sites
     *                                     todo.md (251) already identified
     *     push2 = 1 (64x)              <- pop3
     *     push3 = 1/3/5/2/0            <- pop2, the weapon, same ranking as
     *                                     the distribution documented in (248)
     *     push4 = 0 (61x)              <- pop1
     *
     * NEW, and not in AGENTS.md's tag-21 row: record+0x54 has a second source
     * exactly like tag 4 does -- the allocator sets it from `weapon == 2`. So
     * a Wp_Spas carrier is marked "never uses ActionPoints" by the *script
     * call*, independently of its .ppf. That agrees with todo.md (252), which
     * found FUN_8c0641cc separately hard-coding `record+0x22 == 2 -> Normal
     * Attack`: two mechanisms encoding one rule, shotgunners do not take
     * cover. */
    int trailing   = asb_pop_int(s);   /* pop1 -- 5th DC arg, role untraced */
    int weapon_arg = asb_pop_int(s);   /* pop2 */
    int field24    = asb_pop_int(s);   /* pop3 */
    int cover_ovr  = asb_pop_int(s);   /* pop4 */
    const char *name = asb_pop_str(s); /* pop5 */
    (void)trailing;

    if (!name || !*name) { asb_push_int(s, -1); return; }

    /* Keyed on (name, weapon), matching the DC: the same profile name really
     * does appear with different weapon values, so one record per name would
     * collapse distinct enemies. */
    for (int i = 0; i < g_asb_enemy_profile_count; i++) {
        if (strcasecmp(g_asb_enemy_profiles[i].name, name) == 0 &&
            g_asb_enemy_profiles[i].weapon_arg == weapon_arg) {
            asb_push_int(s, i);
            return;
        }
    }
    if (g_asb_enemy_profile_count >= ASB_MAX_ENEMY_PROFILES) {
        /* The DC hard-errors here with "Not enough enemy profiles allocated". */
        fprintf(stderr, "[asb] create_enemy_profile: pool full (%s)\n", name);
        asb_push_int(s, -1);
        return;
    }

    AsbEnemyProfile *p = &g_asb_enemy_profiles[g_asb_enemy_profile_count];
    memset(p, 0, sizeof(*p));
    strncpy(p->name, name, sizeof(p->name) - 1);
    p->arg24      = field24;         /* record+0x24 */
    p->weapon_arg = weapon_arg;      /* raw script value -- part of the dedupe key */
    /* record+0x22 / +0x58 / +0x23, exactly as FUN_8c06bf28 sets them:
     * `5` means "Wp_Gun AND hand grenades", todo.md (250). */
    if (weapon_arg == 5) { p->weapon = 1; p->grenades = 1; }
    else                 { p->weapon = weapon_arg; }
    p->ballistics = p->weapon - 1;

    p->ppf_loaded = ppf_resolve_and_load(name, &p->ppf);
    if (p->ppf_loaded) {
        /* Both second sources the DC applies AFTER parsing the file. */
        if (cover_ovr != -1)
            p->ppf.cover_bias = (float)cover_ovr / 100.0f;   /* todo.md (251) */
        if (weapon_arg == 2)
            p->ppf.never_action_points = 1;                  /* record+0x54, 0x8c06c008 */
    }

    int idx = g_asb_enemy_profile_count++;
    if (!p->ppf_loaded) {
        fprintf(stderr, "[asb] create_enemy_profile: no .PPF for '%s' (slot %d)\n", name, idx);
    } else {
        /* The .ppf's own tag-1 name is NOT always its filename -- e.g.
         * S22_GS_OUTSIDE3.PPF calls itself "DefaultBiker". 100 files carry
         * only 47 distinct internal names. The script string picks the file;
         * tag 1 names the profile. Both are printed when they differ. */
        char alias[80];
        alias[0] = '\0';
        if (strcasecmp(p->name, p->ppf.name) != 0)
            snprintf(alias, sizeof(alias), " (profile '%s')", p->ppf.name);
        fprintf(stderr, "[asb] enemy_profile[%d] '%s'%s weapon=%d%s hp=%.0f sight=%d/%d "
                        "notice=%d react=%d cover=%.2f blocks=%d%s%s\n",
                idx, p->name, alias, p->weapon, p->grenades ? "+grenades" : "",
                (double)p->ppf.max_health, p->ppf.sight_range, p->ppf.sight_range_alert,
                p->ppf.notice_range, p->ppf.reaction_frames, (double)p->ppf.cover_bias,
                p->ppf.block_count,
                p->ppf.uses_action_points  ? " uses_action_points"  : "",
                p->ppf.never_action_points ? " never_action_points" : "");
    }
    asb_push_int(s, idx);
}

/* The enemy roster -- what API[173] actually places, kept even though this
 * port cannot yet build the enemy itself.
 *
 * The DC gives enemies their own world: a slot table of 0x4d3c-byte records
 * with its own type table and seven behaviour classes, each wiring up a
 * different init/update set. None of that exists here, and inventing it from
 * the spawn arguments alone would be guesswork.
 *
 * What the arguments DO carry is real and complete, verified at a call site
 * (LICENCE_A02.ASB, instr 672-684): a world position, the two patrol/search
 * path names, the behaviour class, and a profile handle from API[172] -- i.e.
 * everything except which model to draw. The model comes from a runtime type
 * table this port does not parse; the .PPF profile name is not it
 * (DefaultBiker has a profile and no model, PUBERTBIKER a model and no
 * profile).
 *
 * So the roster records the placement and says so. That answers "where does
 * this level put its enemies" -- which was an open question in its own right
 * -- and gives the eventual enemy system its input rather than making it
 * re-derive the argument shape. */
#define ASB_MAX_ENEMY_SPAWNS 64

typedef struct {
    int   profile;        /* API[172] handle, or -1 */
    int   behaviour;      /* 0 = foot soldier, 1..6 = the named bosses */
    float pos[3];
    char  patrol_path[32];
    char  search_path[32];
} AsbEnemySpawn;

static AsbEnemySpawn g_enemy_spawns[ASB_MAX_ENEMY_SPAWNS];
static int           g_enemy_spawn_count = 0;

void asb_enemy_spawns_reset(void)
{
    memset(g_enemy_spawns, 0, sizeof(g_enemy_spawns));
    g_enemy_spawn_count = 0;
}

int asb_enemy_spawn_count(void) { return g_enemy_spawn_count; }

int asb_enemy_spawn_at(int i, float out_pos[3], int *behaviour, int *profile)
{
    if (i < 0 || i >= g_enemy_spawn_count) return 0;
    const AsbEnemySpawn *e = &g_enemy_spawns[i];
    if (out_pos) { out_pos[0] = e->pos[0]; out_pos[1] = e->pos[1]; out_pos[2] = e->pos[2]; }
    if (behaviour) *behaviour = e->behaviour;
    if (profile)   *profile   = e->profile;
    return 1;
}

static void api_173(asb_script_t *s)   /* [173] FUN_8c0240c4  spawn_enemy */
{
    /* DC: pops 9 args, forwards to FUN_8c0571f4 (497 lines) -- a real,
     * dedicated enemy-spawning subsystem, separate from the generic
     * FUN_8c09934a/API[14] object spawner: enemies live in their own
     * fixed slot table (DAT_8c14b0bc, 0x4d3c-byte stride, allocated by
     * API[169]/init_enemy_system above), have their own type table
     * (distinct from the generic object-type table), and one argument
     * (values 0-6) selects one of 7 behavior/AI classes, each wiring up
     * a distinct init/update function set.
     *
     * CORRECTION 2026-08-15 (todo.md (232)): this used to guess the 7
     * classes were "plausibly the named enemy types (Sewer_Rat, Spider,
     * PUBERTBIKER, etc.)". They are not -- those are enemy *types* (the
     * .PPF profiles). The 7 classes are the generic foot soldier plus
     * the six named bosses, and each names itself in the clear: every
     * class module loads its own animation set through FUN_8c0bdaac
     * (the .AIA/IANI loader) with a hardcoded path prefix, a few
     * instructions before that class's own second init function.
     *
     *   class  init1        init2        per-frame    path prefix
     *   -----  -----------  -----------  -----------  --------------------
     *     0    FUN_8c065d74 FUN_8c068ca4 FUN_8c06877c (none; generic guard
     *                                                  -- Wp_Gun/Wp_Spas/
     *                                                     Wp_Mp5/Wp_Flame)
     *     1    FUN_8c069f84 FUN_8c06bd10 FUN_8c06bb00 "Enemies\Greywolf\"
     *     2    FUN_8c06cf3c FUN_8c06e5b0 FUN_8c06e448 "Enemies\Ramirez\"
     *     3    FUN_8c068e7c FUN_8c069dbc     --       "Enemies\Gladiator\"
     *     4    FUN_8c05de9c FUN_8c05edc8     --       "Enemies\Adam1\"
     *     5    FUN_8c05ef98 FUN_8c06135c FUN_8c061114 "Enemies\Adam2\"
     *     6    FUN_8c06205c FUN_8c06307c     --       "Enemies\Adam3\"
     *
     * FUN_8c0fb6f0 reads the class back from aiobj+0x28 at 0x8c0fb7ba
     * and dispatches only 0/1/2/5 -- classes 3, 4 and 6 have no
     * per-frame class handler at all.
     *
     * WHICH argument carries it: FUN_8c0571f4 loads it from @(0x13c,r15)
     * (0x8c0576de) -- the 5th stack argument, i.e. arg9 -- and arg9 is
     * the value popped FIRST here, because the push order reverses:
     *   pop1 -> arg9 = behavior class 0..6
     *   pop3 / pop4 -> arg7 / arg6 = the two patrol-path names
     * The pop shape below was already correct; only the reading was not.
     *
     * Two of the 9 arguments are **patrol-path names**, and this is the
     * AGD `PATH` waypoint graph's real gameplay consumer (todo.md (181) --
     * the docs used to say it had none). FUN_8c0571f4 resolves each name in
     * the registry at DAT_8c24fa04 that FUN_8c0c25a8 (the AGD PATH loader)
     * fills, hard-erroring with "Pathname not found: '%s'" on a miss; the
     * first name also gets its first node resolved immediately
     * (FUN_8c0a1ce4) into enemy+0x24/+0x28, the second is optional
     * (strlen-checked) and lands at enemy+0x3c. Real corpus names make the
     * split obvious: Path_Patrol_01..06 and Patrol_Path_06 for the first,
     * Path_Search_01..06 / Path_Search / Path_Alert / Path_Gladiator for
     * the second -- a patrol route plus a search/alert route per enemy.
     *
     * Also sets up weapon-effect particles. See todo.md's "Enemy AI
     * navigation"/"API[173] is the real spawn_enemy" rows. No enemy-roster
     * Ground-truthed via FUN_8c0240c4/FUN_8c0571f4.
     *
     * PARTLY IMPLEMENTED 2026-08-19 (todo.md (273)).  The enemy itself
     * still cannot be built -- see g_enemy_spawns above for why -- but the
     * placement is recorded instead of discarded.  Argument roles read off
     * a real call site (LICENCE_A02.ASB instr 672-684), which pushes
     * `profile, ?, 3148, 100, 2179, "path_patrol_01", "path_search", 0, 0`:
     * the three ints in the middle are a world position, and the last
     * pushed value is the behaviour class, matching the ROM's own
     * @(0x13c,r15) read. */
    int behaviour  = asb_pop_int(s);
    int arg8       = asb_pop_int(s);
    const char *search_path = asb_pop_str(s);
    const char *patrol_path = asb_pop_str(s);
    int z          = asb_pop_int(s);
    int y          = asb_pop_int(s);
    int x          = asb_pop_int(s);
    int arg2       = asb_pop_int(s);
    int profile    = asb_pop_int(s);
    (void)arg8; (void)arg2;

    if (g_enemy_spawn_count < ASB_MAX_ENEMY_SPAWNS) {
        AsbEnemySpawn *e = &g_enemy_spawns[g_enemy_spawn_count];
        e->profile   = profile;
        e->behaviour = behaviour;
        e->pos[0] = (float)x; e->pos[1] = (float)y; e->pos[2] = (float)z;
        snprintf(e->patrol_path, sizeof(e->patrol_path), "%s", patrol_path ? patrol_path : "");
        snprintf(e->search_path, sizeof(e->search_path), "%s", search_path ? search_path : "");
        if (g_enemy_spawn_count < 4)
            fprintf(stderr, "[asb] enemy spawn[%d]: class=%d profile=%d at (%d,%d,%d) "
                    "patrol='%s' search='%s'\n",
                    g_enemy_spawn_count, behaviour, profile, x, y, z,
                    e->patrol_path, e->search_path);
        g_enemy_spawn_count++;
    }

    /* Still 0: the script uses the return value as an enemy handle, and
     * handing back an index into a roster that cannot act would be worse
     * than admitting there is no enemy. */
    asb_push_int(s, 0);
}

static void api_174(asb_script_t *s)   /* [174] FUN_8c024158  trigger_animation_transition */
{
    /* DC: pops (target_state, enemy_ref) and calls
     * FUN_8c0204e8(*(enemy+0x1c), target_state) — the animation
     * blend-graph transition helper already found driving the enemy
     * death/dying pipeline, here exposed as a general-purpose
     * script-facing wrapper (not death-specific). Ground-truthed via
     * FUN_8c024158. This port's much simpler obj->anim/anim_clip model
     * has no equivalent of that per-enemy animation blend graph, so pop
     * the 2 values to keep the stack balanced (previous stub popped
     * nothing — same bug class as API[397] etc.). */
    asb_pop_int(s);
    asb_pop_int(s);
}

static void api_175(asb_script_t *s)   /* [175] FUN_8c0241f8  set_enemy_facing_angle */
{
    /* DC: pops (angle_degrees, enemy_ref); the angle is wrapped to
     * 0-360 (checked against 0x168) before being scaled and forwarded
     * to FUN_8c05b8a0, which writes it into 3 fields on the enemy's
     * linked-model sub-object (enemy+0x20 -> +0x74/+0x318/+0x7c, a
     * heading/rotation value stored redundantly across a few transform
     * fields) -- a real "set this enemy's facing direction" call. 42
     * real corpus call sites across 16 scripts. The 2nd popped value's
     * exact role (a turn duration/speed, forwarded to FUN_8c05b8a0 as
     * its own 2nd arg) wasn't individually confirmed this pass. No
     * enemy-roster system exists on this port, so pop the 2 values to
     * keep the stack balanced (previous stub already had the correct
     * shape). Ground-truthed via FUN_8c0241f8/FUN_8c05b8a0. */
    asb_pop_int(s);
    asb_pop_int(s);
}

static void api_176(asb_script_t *s)   /* [176] FUN_8c024254  get_object_field_0x1c */
{
    /* DC: pops a ref, forwards to FUN_8c024254, which is a trivial
     * generic getter -- return *(int*)(object + 0x1c), pushed back as
     * a ref. Extremely widely used (189 real corpus call sites across
     * 38 different scripts, spanning many unrelated script types, not
     * just enemy-adjacent ones) -- a fundamental, generic accessor, not
     * a one-off. Deliberately NOT named for a specific semantic
     * ("linked target"/"aim reference"/etc.): +0x1c's exact meaning
     * varies by which object type is passed in (this codebase reuses
     * offsets across different object "kinds" elsewhere, e.g. the
     * documented obj+0x1e8 state-byte reuse), and no single consistent
     * downstream consumer pattern was found across real call sites to
     * disambiguate it further this pass. Ground-truthed via
     * FUN_8c024254.
     *
     * 2026-07-24 safety fix: the placeholder return was `0`, and
     * `S05_LAB.ASB` (a real, reachable level) has 3 real corpus call
     * sites where this API's result feeds DIRECTLY into `API[21]`/
     * `hide_object` or `API[22]`/`show_object` with zero intervening
     * instructions (confirmed via direct disassembly, not just corpus-
     * usage proximity) -- e.g. instruction 899: `CALL_API 176` then
     * instruction 900: `CALL_API 21`, popping API[176]'s own pushed
     * result straight through as the hide-target handle. Since
     * `API[21]`/`[22]` are now real, implemented effects on this port
     * (they toggle `OBJ_FLAG_VISIBLE`, see their own comments) rather
     * than the no-ops they used to be, a `0` placeholder here is a live
     * hazard: `asb_resolve_obj(0)` resolves to whatever real object
     * currently occupies objman slot `0` (commonly Jack) -- meaning
     * this script would have silently hidden/shown the player instead
     * of safely no-op'ing. Changed the placeholder to `-1`, which
     * `asb_resolve_obj()`'s own bounds check (`handle < 0`) already
     * safely rejects, matching this codebase's existing convention
     * elsewhere for exactly this hazard (see e.g. API[371]'s comment:
     * "-1 prevents callers from using slot 0 (Jack)"). No behavior
     * change for any consumer that doesn't specifically special-case
     * `0` as a handle.
     *
     * IDENTIFIED 2026-08-20 (todo.md (280)) -- the "meaning varies by
     * object type, not disambiguated this pass" caveat above can be
     * narrowed to a single reading, from the call sites rather than from
     * the ROM.  S05_LAB.ASB, six times in a row:
     *
     *     CALL_API 173            enemy placement -> a handle
     *     ... STORE               into frame_a+84+i*4
     *     ... DEREF_INT
     *     CALL_API 176            <- this API
     *     ADDR_B 244; PUSH 1.0
     *     CALL_API 24             bind_object_to_named_light(RESULT, ...)
     *
     * API[24] takes an OBJECT.  API[173] returns an ENEMY.  So `+0x1c`
     * is the enemy record's own object pointer -- which the ROM confirms
     * independently: FUN_8c0d8410's projectile-hit loop walks the enemy
     * table and tests `enemy+0x1c == hit_record+0x20`, the struck object.
     * The instruction-899 site feeding API[21]/hide_object is the same
     * shape with a different consumer.
     *
     * DELIBERATELY STILL -1, and this is the interesting part.  The
     * obvious "fix" is to return the handle unchanged, since this port's
     * handles already ARE object indices.  That would re-open the exact
     * hazard the 2026-07-24 note above closed: `api_173` pushes `0` on
     * purpose ("handing back an index into a roster that cannot act
     * would be worse than admitting there is no enemy"), so the identity
     * would hand API[24] and API[21] the handle `0` -- Jack.  The
     * blocker is not this API; it is that API[173]'s roster is recorded
     * (g_enemy_spawns) and never instantiated as objects.  When it is,
     * this becomes: look up the spawn record, return the object it
     * created.  Until then -1 is the correct answer, not a placeholder. */
    asb_pop_int(s); asb_push_int(s, -1);
}

static void api_177(asb_script_t *s)   /* [177] FUN_8c02427c  get_enemy_target_record */
{
    /* DC: pops 1 int (enemy handle) and pushes
     * *(int*)(*(int*)(enemy+0x1c) + 0x1ec).
     *
     * CORRECTED 2026-07-31 — this used to be called
     * `get_enemy_lighting_handle`. `object+0x1ec` is NOT a lighting
     * handle; it is the object's **perception-target record**. See
     * API[330] below for the full ground truth and the register-exact
     * field map. Nothing in the chain that creates, dispatches, scores
     * or consumes that record ever touches a colour, an intensity or
     * the renderer.
     *
     * Ground-truthed via FUN_8c02427c. **0 corpus call sites** — no
     * script in the 297-script corpus reads a target record back, so
     * the returned value is unobservable either way; the established
     * -1 "no record" sentinel is kept rather than changed for its own
     * sake. This port has no AI perception, so there is no record. */
    asb_pop_int(s);
    asb_push_int(s, -1);
}

static void api_178(asb_script_t *s)   /* [178] FUN_8c0242a8  set_enemy_alert_flag */
{
    /* DC: pops (flag_bits, enemy_ref) and forwards straight into
     * FUN_8c05ddcc(enemy_ref, flag_bits) -- the already-ground-truthed
     * alert-flag setter that ORs a bit into enemy+0x114 (see the "Alert
     * propagation between enemies" row's Follow-up 2: same primitive
     * `Alert_others` uses on nearby same-faction enemies). Found while
     * decoding a real script's event handler (S22_GS.ASB's event-30
     * handler): called there with literal flag `2` against 2 specific
     * named-array enemy slots, alongside a whole-roster broadcast
     * (API[185] below) -- reads as a scripted "sound the alarm" trigger,
     * not player-initiated alert propagation. Ground-truthed via
     * FUN_8c0242a8. No AI/alert system exists on this port, so pop the 2
     * values to keep the stack balanced (previous stub popped nothing --
     * same bug class as API[397] etc.). */
    asb_pop_int(s);
    asb_pop_int(s);
}

static void api_179(asb_script_t *s)   /* [179] FUN_8c0242d8  register_named_patrol_path */
{
    /* DC: pops (name_ref, slot_index, enemy_ref), resolves the named
     * patrol-path resource via the already-known FUN_8c0a1c68 (same
     * "Pathname not found: %s" call used by the enemy-spawn patrol-path
     * lookup), and stores the resolved pointer into the enemy's own
     * path-slot array at enemy_ref+0x38+slot_index*4 — a companion
     * "load/register named patrol path" call sitting next to API[180]
     * change_enemy_path below. Ground-truthed via FUN_8c0242d8. No enemy
     * AI/patrol-path system exists on this port, so pop the 3 values to
     * keep the stack balanced (previous stub popped nothing — same bug
     * class as API[397] etc.). */
    asb_pop_ref(s);
    asb_pop_int(s);
    asb_pop_int(s);
}

static void api_180(asb_script_t *s)   /* [180] FUN_8c02432c  change_enemy_path */
{
    /* DC: pops (path_index, enemy_ref); hard-errors if path_index > 2
     * (max 3 patrol-path slots per enemy), otherwise calls
     * FUN_8c05b9a8(enemy, path_index) to switch the enemy's active
     * patrol path. Ground-truthed via FUN_8c02432c — a clean,
     * high-confidence, string-named find. No enemy AI/patrol-path system
     * exists on this port, so pop the 2 values to keep the stack balanced
     * (previous stub popped nothing — same bug class as API[397] etc.). */
    asb_pop_int(s);
    asb_pop_int(s);
}

static void api_181(asb_script_t *s)   /* [181] FUN_8c024374  warp_enemy_to_nearest_path_point */
{
    /* DC: pops 4 ints -- (x,y,z) numerically converted to float via a
     * genuine (float)int_value cast in the callee, plus an enemy
     * handle -- forwards to FUN_8c058cfc, now fully traced. It calls
     * FUN_8c0a1ce4(enemy's assigned path (enemy+0x24), &position,
     * out) -- the confirmed "find nearest waypoint" companion to the
     * named-path-lookup function this project's API[173]/spawn_enemy
     * investigation already ground-truthed -- and stores the result
     * into BOTH enemy+0x2c and enemy+0x30, the exact "current tracked
     * node"/"previous node" fields this session's A*-navigation-
     * executor investigation (FUN_8c0dd57c/[7f0]/[da44]) already
     * ground-truthed. It also writes the raw position itself into a
     * sub-object at enemy+0x1c+8. Reads as a real "snap this enemy
     * onto the nearest point on its own patrol path, given a world
     * position" call -- a teleport/re-anchor primitive, not a normal
     * per-frame movement step. 7 real corpus call sites. No enemy-
     * roster/pathfinding system exists on this port, so pop the 4
     * values to keep the stack balanced (previous stub popped nothing
     * -- same bug class as API[397] etc.). Ground-truthed via
     * FUN_8c024374/FUN_8c058cfc/FUN_8c0a1ce4. */
    asb_pop_int(s); asb_pop_int(s); asb_pop_int(s); asb_pop_int(s);
}

static void api_182(asb_script_t *s)   /* [182] FUN_8c0243cc  enemy_subgoal_push(enemy_ref, subgoal_type, arg2..arg9) */
{
    /* Real body pops 11 ints total: a leading arg, then a fixed-size
     * 10-element array (a "1" marker prepended, then 9 more popped
     * values), and calls FUN_8c05c234(leading_arg, ???, &array). Inside,
     * FUN_8c05c234 switches on array[1] (the FIRST of the 9 array
     * values, i.e. the 2nd script-pushed argument overall) across a
     * genuinely huge dispatch table -- cases 0x0-0x46 (70 entries),
     * confirmed real by reading the full switch, not just a sample. Each
     * case pushes a different typed entry onto a per-enemy "subgoal"
     * queue (0x94-byte stride, cap 0x20 per enemy/per-queue -- see
     * FUN_8c0e21f0 -- `enemy+0x4b60+queue*4` = count, `enemy+0x160+
     * queue*0x1280+count*0x94` = queue base, `+0` = type byte, `+1` =
     * a `strcpy`'d human-readable name string, `+0x1a` = queue index).
     * **Every single case's real name string extracted this session**
     * (each push-function `strcpy`s a literal name into the queued
     * entry via `FUN_8c1247d4` -- confirmed real strcpy per this
     * project's own corpus-wide gotcha note -- letting every case be
     * identified without needing to understand its full math).
     * **IMPORTANT CORRECTION/CAVEAT, found immediately after finishing
     * this table**: this whole dispatcher was already the subject of a
     * MUCH deeper, 29-follow-up investigation in an earlier session
     * (see the memory index's `project-enemy-goal-dispatcher` entry
     * and this project's own `todo.md` "Enemy combat FSM" row,
     * Follow-up 2 onward) -- most of these names were already
     * individually ground-truthed there, several with real behavioral
     * tracing this session's table does NOT add (execution order is a
     * genuine LIFO stack, not push order; a consume-side executor
     * exists per case; boss-cluster semantics are traced in depth).
     * This table's real, non-redundant contribution is narrower than
     * it first looks: it CORRECTS that earlier investigation's own
     * Follow-up 2, which explicitly checked ~20 push functions and
     * concluded "none contain any embedded strings, so the push side
     * alone can't yield semantic names" -- that conclusion was wrong;
     * the embedded `FUN_8c1247d4` name-copy call was evidently missed
     * in that pass. So: a faster, complete, independently-verified
     * cross-check of names already known via the harder consume-side
     * route, not a first discovery. See `todo.md`'s row for the fuller
     * self-correction. Complete table (case: name -- target function):
     * 0x00 Go_To (FUN_8c0e02b0) | 0x01 Get_To (FUN_8c0e03bc) |
     * 0x02 Turn_Towards (FUN_8c0e0ae0) | 0x03/0x04 Quick_Turn_Towards
     * (FUN_8c0e0b7c, 2 call shapes: explicit target vs. a fixed
     * enemy-relative field) | 0x05 Fire (FUN_8c0e0820) | 0x06 Reload
     * (FUN_8c0e08a8) | 0x07 UnReady_Weapon (FUN_8c0e06a8) | 0x08
     * Remove_Aim (FUN_8c0e0764) | 0x09 Get_Within_Firing_Range
     * (FUN_8c0e04d0) | 0x0b Get_Up (FUN_8c0e0930) | 0x0c Fall_Down
     * (FUN_8c0e09b8) | 0x0d Halt (FUN_8c0e0a4c) | 0x0e Align_with_dir
     * (FUN_8c0e0c38) | 0x0f Change_path (FUN_8c0e0cd0) | 0x11
     * Do_Nothing (FUN_8c0e0e00, also reused by 0x2f with an RNG'd
     * (FUN_8c0b6cc4) argument) | 0x12 Reaction (FUN_8c0e0eb0) | 0x13
     * Alert_others (FUN_8c0e0f78) | 0x14 Gun_Attack (FUN_8c0e100c) |
     * 0x15 Update_Caution (FUN_8c0e1094) | 0x16 Speech (FUN_8c0e1164) |
     * 0x17 Set_Head_Mode (FUN_8c0e1814) | 0x18 Wait_Other_Anim
     * (FUN_8c0e1210) | 0x19 Wait_Other_UB_Anim (FUN_8c0e1298) | 0x1a
     * Dodge (FUN_8c0e1320) | 0x1b Goal_Completed (FUN_8c0e13e4) | 0x1c
     * Activate_Stimuli (FUN_8c0e146c) | 0x1d Deactivate (FUN_8c0e1500) |
     * 0x1e Play_Other_Anim (FUN_8c0e15b0) | 0x1f Set_Focus
     * (FUN_8c0e1756) | 0x20 Wait (FUN_8c0e18d4) | 0x21
     * Rise_from_Crouch (FUN_8c0e1980) | 0x22 Crouch_if_clear
     * (FUN_8c0e1a30) | 0x23 Synchronize (FUN_8c0e1ab8) | 0x24 Stand_up
     * (FUN_8c0e1b58) | 0x25 Sleep (FUN_8c0e1c08) | 0x26 Feel_Door
     * (FUN_8c0e1c9c) | 0x27 Remove_Previous (FUN_8c0e1d6c) | 0x28
     * Stumble (FUN_8c0e1df4) | 0x29 Stealth_Attacked (FUN_8c0e1ec0) |
     * 0x2a Set_Guard_Pos_here (FUN_8c0e1f48) | 0x2b
     * Get_To_Last_Seen_Hero_Position (FUN_8c0e1fd0) | 0x2c DISSAPEAR
     * [sic] (FUN_8c0e2058) | 0x2d DIE (FUN_8c0e20e0) | 0x2e
     * FIRE_FOREVER (FUN_8c0e2168) | 0x2f Do_Nothing+RNG (see 0x11) |
     * 0x30 genuine no-op (empty case body, no push at all) | 0x31
     * THROW_GRENADE (FUN_8c0e21f0, previously the only confirmed case)
     * | 0x32 RESET_GOAL_AGE (FUN_8c0e2278) | 0x33 EMPTY_SUBGOAL_QUES
     * [sic] (FUN_8c0e2300) | 0x35/0x36/0x37 unnamed (FUN_8c0e247c/
     * FUN_8c0e2408/FUN_8c0e24f0 -- push a type byte with NO name string
     * at all, the only 3 "silent" entries in the whole table) | 0x3a
     * Script_Message (FUN_8c0e2674) | 0x3b All_Search (FUN_8c0e273c) |
     * 0x3c Start_Other_Anim (FUN_8c0e1682) | 0x3d Adam2_Fire_Grenade
     * (FUN_8c0e27c4) | 0x3e Adam2_Fire_Laser (FUN_8c0e2858) | 0x40
     * SetTurnSpeed (FUN_8c0e2974) | 0x42 Adam3_HitHeroOneHand
     * (FUN_8c0e2ac4) | 0x43 Adam3_HitHeroTwoHands (FUN_8c0e2b54) | 0x44
     * StopVertexColorAnimation (FUN_8c0e2be4) | 0x45
     * StartVertexColorAnimation (FUN_8c0e2c78) | 0x46
     * MaintainPositionXZ (FUN_8c0e2d0c). Cases 0x0a/0x10/0x34/0x39/
     * 0x3f/0x41 have no case label at all (fall to `default`, which
     * calls `FUN_8c04ca44(s_Unhandled_Subgoal_in_enemy_c_...)` -- a
     * real DC runtime-error path, confirming these 6 values are
     * genuinely unused/reserved, not a decompiler gap). The `Adam2_*`/
     * `Adam3_*`-named cases are boss-specific (see this project's
     * confirmed Adam1/2/3 boss-cluster writeup in the enemy-goal-
     * dispatcher doc) -- concrete evidence this same subgoal-push
     * mechanism is the boss AI's action vocabulary too, not just
     * regular enemies. The consumption/execution side of the subgoal
     * queue (what actually *runs* a queued subgoal once popped) is
     * still not found -- that remains the natural next step for a
     * future pass, now that every push-side case has a name to search
     * for. Left as a stub (pop-only, no behavior) since implementing
     * any single subgoal type meaningfully still needs the consumer
     * side traced. */
    for (int i = 0; i < 11; i++) asb_pop_int(s);
}

static void api_183(asb_script_t *s)   /* [183] FUN_8c024428  store_int_indirect */
{
    /* DC: pops (value, dest_ref) and writes *dest_ref = value — a script
     * "out parameter" write via an ADDR_A-computed pointer into the
     * caller's own frame_a — then clears _DAT_8c2355a8. That global is
     * no longer untraced: it is the one-shot latch on event 0x1c
     * ("the enemy roster is empty"), armed to 1 by the enemy-pool
     * allocator FUN_8c056c4c so the trivially-true empty roster at level
     * start cannot fire it, and tested each frame by FUN_8c0591ac. So
     * this API re-arms that broadcast as a side effect of an unrelated
     * variable store — odd, but it is what the ROM does. Nothing to do
     * here: no script in the corpus handles 0x1c (todo.md (176)).
     * Ground-truthed via FUN_8c024428. Safe to implement faithfully: this port's ADDR_A
     * opcode (asb_vm.c) always pushes a valid frame_a-relative pointer,
     * and frame_a is sized to fit every ADDR_A offset the script uses. */
    int32_t value = asb_pop_int(s);
    void   *dest  = asb_pop_out(s);
    if (dest) memcpy(dest, &value, 4);
}

static void api_184(asb_script_t *s)   /* [184] FUN_8c024458  set_enemy_flags_0x118 */
{
    /* DC: pops (enable_bool, mask, enemy_ref); if enable_bool==0 clears
     * `mask` bits from enemy+0x118, else ORs them in. A 3rd distinct
     * per-enemy flags word, sitting directly adjacent to the 2 already
     * ground-truthed ones this project has extensively mapped:
     * enemy+0x110 (grenade/danger-marker flee reaction, sound-alert
     * bit 0x80000, etc. -- set via the confirmed FUN_8c05dd9c, OR-only)
     * and enemy+0x114 (the Alert_others/alarm-trigger flags -- set via
     * FUN_8c05ddcc, also OR-only). This API is more general than
     * either of those 2 native helpers: it can both set AND clear bits
     * on its own word, not just OR. Only 2 real corpus call sites --
     * a rare, minor API, not individually traced to a specific bit
     * meaning this pass. No enemy-flags system exists on this port,
     * so pop the 3 values to keep the stack balanced (previous stub
     * already had the correct shape). Ground-truthed via
     * FUN_8c024458. */
    asb_pop_int(s); asb_pop_int(s); asb_pop_int(s);
}

static void api_185(asb_script_t *s)   /* [185] FUN_8c0244a8  broadcast_alert_position_to_enemies */
{
    /* DC: pops 4 values (a flag/mode int, then 3 floats forming a position
     * vector) into a stack buffer, then calls FUN_8c05d30c(&vec) -- which
     * loops `local_c < DAT_8c14b0cc` (the confirmed live enemy count) once
     * per active enemy. Ghidra could not recover the real per-iteration
     * call inside that loop (misattributed to the unrelated FPU-mode-setup
     * helper FUN_8c123e20, the same class of decompiler illegibility
     * documented elsewhere in this project) -- but the loop shape alone
     * (iterate every enemy, pass a position vector) reads as a "broadcast
     * this location to the whole enemy roster" call. Found alongside
     * API[178] above in S22_GS.ASB's event-30 handler, called right after
     * 2 specific named enemies get their alert flag set -- together this
     * looks like a scripted alarm/alert trigger: alert 2 key enemies by
     * name, then tell every enemy where to converge. Ground-truthed via
     * FUN_8c0244a8; the inner per-enemy call itself is NOT resolved. No
     * AI/alert system exists on this port, so pop the 4 values to keep
     * the stack balanced (previous stub popped nothing). */
    asb_pop_int(s);
    asb_pop_int(s);
    asb_pop_int(s);
    asb_pop_int(s);
}

static void api_186(asb_script_t *s)   /* [186] FUN_8c02450c  set_enemy_ai_state(enemy, state_id, arg3, detect_radius) */
{
    /* Completing a trace left "untraced": FUN_8c05ba96 pops
     * (enemy_ptr, state_id, arg3, detect_radius) and is the enemy AI's
     * MASTER STATE-NAME TABLE -- a 54-case switch on state_id (1-0x36)
     * that writes a human-readable state-name string into enemy+0x120
     * (almost certainly what the animation/debug system displays or uses
     * to pick a clip) and a "state category" into enemy+0x4c8c (0/1/2/3,
     * likely idle/searching/?/combat given which cases set which value).
     * detect_radius gets squared (avoiding sqrt at compare time, a
     * classic distance-check optimization) into enemy+0x4b7c using a
     * global scale factor DAT_8c147b38 -- the same global API[535]
     * (FUN_8c016cec, a mislabeled "net_op" this session left unfixed for
     * lack of a confident name) rescales, suggesting that function tunes
     * a global detection-range multiplier.
     *
     * This is the concrete ground truth for todo.md Phase 6's "Enemy
     * combat FSM (patrol -> alert -> attack)" row -- the full state
     * vocabulary, generic states: FindHero, Guard, Guard2, Patrol,
     * Pass_out, Get_Up, Investigate, Investigate_Sighting, Close_Combat,
     * Shot_Response, Shot_Fight_Object, Stumble, Evade_Friendly_Fire,
     * Sit_and_Sleep, Avoid_Danger, Find_hero_lose_interest, Alerted,
     * Wander, GetToLastSeenHeroPosition, Alerted_By_Sound,
     * Investigate_Enemy_Down; plus per-boss states for three named
     * bosses: Greywolf (KillHero, FinalPos, WalkToFinalPos,
     * FinalPos_KillHero, Falldown, GotoActionPoint), Ramirez (Holdground,
     * Chickenrun, Falldown), and the Adam1/Adam2/Adam3 + Gladiator family
     * (PrimaryBehavior, Charge, Attack, ShotAt, Stumble, LoseInterest,
     * Die, FaceHero, FireCannon, FireLaser, RandomTurn,
     * FireCannonNoTracking, FireWeapon_Random, Wander, HitHero,
     * HitByHero). Ground-truthed via FUN_8c02450c/FUN_8c05ba96. No enemy
     * AI/animation-name system exists on this port, so pop the 4 values
     * to keep the stack balanced (previous stub popped nothing -- same
     * bug class as API[397] etc.).
     *
     * WIRED 2026-08-06 (todo.md (97)): the `enemy+0x4c8c` "state category"
     * this comment already guessed at ("0/1/2/3, likely idle/searching/?/
     * combat") is the per-enemy ALERT LEVEL, and the global level that both
     * the radar's WARNING/DANGER overlay and the adaptive combat music read
     * is the MAX of it across the roster (FUN_8c0591ac). The full 54-case
     * mapping was recovered from the jump table at 0x8c05bb4c; the array
     * below is that table verbatim, and it fills in the "?": 1 = a suspicion
     * (Investigate / Get Up), 2 = actively searching, 3 = combat.
     *
     * -1 marks the ten Adam2_/Adam3_ boss states, which write no value at
     * all and so leave the previous level standing.
     *
     * MEASURED 2026-08-06, and it changes what this wiring is worth: a scan
     * of the whole 456-script corpus for `CALL_API 186` (the 8-byte pair
     * u32 opcode 0x07 + u32 186) finds **zero** call sites. The method is
     * sound -- the same scan reproduces API[416] at 215 sites, API[420] at
     * 98, API[201] at 8, all ~43% above the counts recorded here, exactly
     * the ratio expected since the corpus grew 297 -> 456 scripts.
     *
     * So API[186] is script-side dead. FUN_8c05ba96 has two callers: this
     * API wrapper, and FUN_8c098fc8 -- a subgoal-stack worker (counter at
     * obj+0x4b74, 0x2c-stride entries, switch on the entry type, case 1
     * calling the state table) reached through a function pointer, i.e.
     * the enemy AI's own goal dispatcher. That is how states are really
     * set: engine-internal, never from a script.
     *
     * This port has no enemy AI and no spawn_enemy, so the code below can
     * never run today. It is kept because the table is the ground truth a
     * future AI port needs, and because it is correct the moment either
     * path exists -- but do not read it as a live feature. */
    static const signed char ALERT_BY_STATE[55] = {
        /* 0 unused */ -1,
        /*  1 FindHero                  */ 2,
        /*  2 (shares Avoid Danger)     */ 3,
        /*  3 Guard                     */ 0,
        /*  4 Guard2                    */ 0,
        /*  5 Patrol                    */ 0,
        /*  6 Die                       */ 0,
        /*  7 Pass out                  */ 3,
        /*  8 Get Up                    */ 1,
        /*  9 Investigate               */ 1,
        /* 10 Investigate Sighting      */ 1,
        /* 11 Close Combat              */ 3,
        /* 12 Shot Response             */ 3,
        /* 13 Shot Fight Object         */ 3,
        /* 14 Stumble                   */ 3,
        /* 15 Evade Friendly Fire       */ 3,
        /* 16 Sit and Sleep             */ 0,
        /* 17 Avoid Danger              */ 3,
        /* 18 Find hero, lose interest  */ 0,
        /* 19 Alerted                   */ 3,
        /* 20 Wander                    */ 3,
        /* 21 GetToLastSeenHeroPosition */ 3,
        /* 22 Greywolf_KillHero         */ 3,
        /* 23 Greywolf_FinalPos         */ 3,
        /* 24 Greywolf_WalkToFinalPos   */ 3,
        /* 25 Greywolf_FinalPosKillHero */ 3,
        /* 26 Greywolf_Falldown         */ 3,
        /* 27 Greywolf_GotoActionPoint  */ 3,
        /* 28 Ramirez_Holdground        */ 3,
        /* 29 Ramirez_Chickenrun        */ 3,
        /* 30 Ramirez_Falldown          */ 3,
        /* 31 Adam1_PrimaryBehavior     */ 0,
        /* 32 Adam1_Charge              */ 0,
        /* 33 Adam1_Attack              */ 0,
        /* 34 Adam1_ShotAt              */ 0,
        /* 35 Adam1_Stumble             */ 0,
        /* 36 Adam1_LoseInterest        */ 0,
        /* 37 Adam1_Die                 */ 0,
        /* 38 Gladiator PrimaryBehavior */ 0,
        /* 39 Gladiator Charge          */ 0,
        /* 40 Gladiator Attack          */ 0,
        /* 41 Gladiator Stumble         */ 0,
        /* 42 Alerted By Sound          */ 3,
        /* 43 Stun                      */ 0,
        /* 44 Investigate Enemy Down    */ 2,
        /* 45 Adam2_Die                 */ -1,
        /* 46 Adam3_Wander              */ -1,
        /* 47 Adam3_HitHero             */ -1,
        /* 48 Adam3_HitByHero           */ -1,
        /* 49 Adam2_FaceHero            */ -1,
        /* 50 Adam2_FireCannon          */ -1,
        /* 51 Adam2_FireLaser           */ -1,
        /* 52 Adam2_RandomTurn          */ -1,
        /* 53 Adam2_FireCannonNoTrack   */ -1,
        /* 54 Adam2_FireWeapon_Random   */ -1,
    };

    /* LIFO: the last value pushed pops first. */
    int detect_radius = asb_pop_int(s);
    int arg3          = asb_pop_int(s);
    int state_id      = asb_pop_int(s);
    int enemy_ref     = asb_pop_int(s);
    (void)detect_radius; (void)arg3;

    if (state_id >= 1 && state_id <= 54) {
        int lvl = ALERT_BY_STATE[state_id];
        if (lvl >= 0) {
            /* States 8/9/10 only ever RAISE the level on the DC (`mov #1`,
             * `cmp/ge`, skip if already >= 1), so an Investigate must not
             * demote an enemy that is already in combat. */
            if (state_id >= 8 && state_id <= 10) {
                if (lvl > hud_radar_get_alert())
                    hud_radar_set_enemy_alert(enemy_ref, lvl);
            } else {
                hud_radar_set_enemy_alert(enemy_ref, lvl);
            }
        }
    }
}

static void api_187(asb_script_t *s)   /* [187] FUN_8c024550  set_dynamic_head_mode */
{
    /* DC: pops 5 ints (3 numerically converted to float via a genuine
     * (float)int cast in the callee, then a mode int, then an object/
     * ref int — all popped via the DC's pop_int helper, not pop_float);
     * hard-errors if mode == 2 ("Dynamic Head mode can't be set f[or]..."),
     * otherwise forwards 3 floats + mode + ref to FUN_8c05d444 — a
     * procedural head-look/head-tracking system with at least 3 modes
     * (0-2). Ground-truthed via FUN_8c024550 (todo.md's "Deep re-pass 11"
     * find, a genuinely new character-animation subsystem). No head-
     * tracking system exists on this port, so pop the 5 values to keep
     * the stack balanced (previous stub popped nothing — same bug class
     * as API[397] etc.). */
    asb_pop_int(s); asb_pop_int(s); asb_pop_int(s); asb_pop_int(s); asb_pop_int(s);
}

static void api_188(asb_script_t *s)   /* [188] FUN_8c0245c4  add_laser_sight */
{
    /* Completing a trace left "untraced": FUN_8c092ce8 registers a
     * (origin, target) pointer pair into a fixed 10-slot array
     * (hard-errors "Too many laser sights" past slot 10, matching
     * DC-style fixed-pool allocation elsewhere in this codebase), pops 1
     * int (enemy handle), forwards 2 pointers derived from it
     * (enemy+0x20+0x1c8, enemy+0x20+0xb0 -- plausibly a weapon-mount
     * transform and a beam-target point) to the register call. Ground-
     * truthed via FUN_8c0245c4/FUN_8c092ce8. No laser-sight rendering
     * exists on this port, so pop the value to keep the stack balanced
     * (previous stub popped nothing — same bug class as API[397] etc.);
     * behavior not implemented. */
    asb_pop_int(s);
}

static void api_189(asb_script_t *s)   /* [189] FUN_8c0245ee  get_owner_id */
{
    asb_pop_ref(s);  /* object ptr (DC: pop_int used as ptr at +0x15c/+0x11c) */
    asb_push_int(s, -1);
}

static void api_190(asb_script_t *s)   /* [190] FUN_8c02463c  set_enemy_detect_stats */
{
    /* DC: pops (value, enemy_ref); writes the same popped int into 4
     * fields on the target's own sub-struct (*(enemy_ref+0x20)):
     * +0xbc and +0xb0 as floats, +0x324 and +0x320(=800) as ints -- none
     * of these match the already-catalogued enemy-struct offsets from
     * this project's other AI investigations (turn-speed +0x18, Reaction
     * duration +0x34, state name +0x120, state category +0x4c8c), so
     * these are 4 newly-seen fields, purpose unconfirmed beyond "reset to
     * this value." Found alongside API[178]/[185] above in S22_GS.ASB's
     * event-30 alarm-trigger handler, called with literal `1` right after
     * setting a named enemy's alert flag -- plausibly a detection-state
     * reset (e.g. "fully alert" sensor values) paired with the alert flag
     * set just before it, not confirmed further. Ground-truthed via
     * FUN_8c02463c. No AI/alert system exists on this port; correct pop
     * shape already, comment-only. */
    asb_pop_int(s);
    asb_pop_int(s);
}

static void api_191(asb_script_t *s)   /* [191] FUN_8c024694  tick_enemy_ai_now */
{
    /* DC: pops 1 int (enemy ref), resolves it via FUN_8c0dc150 and calls
     * FUN_8c0fb6f0(*(enemy+0x20)) — the enemy behavior-class per-frame
     * update dispatcher.
     *
     * CORRECTION 2026-08-14 (todo.md (230)): this line used to read
     * "FUN_8c0fb6f0(enemy+0x20, enemy)", i.e. two arguments. It takes
     * exactly ONE. Read from the opcodes: the prologue reserves a 9644-byte
     * frame (`add #-0xda54,r15`) and stores only r4 (at r15+0x25a8); r5 is
     * never touched, and neither call site (0x8c0246a6 here, 0x8c0586ec in
     * the per-frame enemy loop) loads r5 at all. Both pass `enemy[0x20]`,
     * the AI/behaviour sub-object -- NOT the enemy record. Its entry gate
     * reads `aiobj[0x2c]`, which FUN_8c0fab50 sets to the enemy's own
     * GameObject (proved at 0x8c0fabc4), and skips when that object's
     * draw-path selector `+0x1e5 == 2` or its `+0x1e2` flag is non-zero.
     * This also closes the "+0x2c" wall recorded in todo.md's spawn-
     * function row: +0x2c is an offset inside the AI object, not inside
     * the enemy record and not inside the GameObject.
     *
     * Reads as a script-facing
     * "manually tick this enemy's AI update right now" call (e.g. so a
     * cutscene/trigger script can force an immediate reaction). Ground-
     * truthed via FUN_8c024694. No enemy AI/behavior-class dispatcher is
     * modeled on this port, so pop the value to keep the stack balanced
     * (previous stub popped nothing — same bug class as API[397] etc.). */
    asb_pop_int(s);
}

static void api_192(asb_script_t *s)   /* [192] configure_enemy_attack_cycle(enemy, ...) (tentative) — FUN_8c0246bc -> FUN_8c0fb460 */
{
    /* DC: pops 8 values (7 ints + 1 u16), forwards 6 of them plus the
     * enemy's AI record to FUN_8c0fb460, and writes the u16 into
     * enemy+0x20+0x114. FUN_8c0fb460 writes a full weapon/attack-cycle
     * configuration block into the enemy record: two inverse-rate floats
     * (`1/burst_count`, `1/rate`, defaulting the divisor to 1 if 0), an
     * "active" flag (`+0x120=1`), and 4 more raw parameters
     * (`+0x124`/`0x128`/`0x130`/`0x134`) — and, if the last of those is
     * non-zero, clears `enemy+0x230`/`+0x330` to `0`. Those exact two
     * fields are the **same ones `FUN_8c0fb6f0`'s per-class weapon-fire
     * logic clears when starting an attack-animation cycle** (already
     * ground-truthed in the systematic-sweep enemy-AI work) — confirming
     * this is the **attack-cycle configuration/setup call** feeding that
     * dispatcher (burst count, fire rate, and weapon parameters).
     * Ground-truthed via FUN_8c0246bc -> FUN_8c0fb460. No enemy AI
     * record is modeled on this port, so pop the 8 values to keep the
     * stack balanced (previous stub popped nothing — same bug class as
     * API[397] etc.). */
    for (int i = 0; i < 8; i++) asb_pop_int(s);
}

static void api_193(asb_script_t *s)   /* [193] FUN_8c024744  copy_enemy_transform_snapshot(enemy_ref) (tentative) */
{
    /* DC: pops 1 int (enemy ref); the 8-byte transform copy (object+0x74
     * -> enemy+0x4b90) is entirely internal, no further VM operands.
     * Ground-truthed via FUN_8c024744. No per-enemy AI record is modeled
     * on this port, so pop the ref to keep the stack balanced (previous
     * stub popped nothing — same bug class as API[397] etc.). */
    asb_pop_int(s);
}

static void api_194(asb_script_t *s)   /* [194] FUN_8c024788  despawn_enemy(enemy_ref) */
{
    /* DC: pops 1 int (enemy record pointer), forwards to FUN_8c05b990 —
     * zeroes the record's first field (`*param_1 = 0`) and clears the
     * confirmed visibility-toggle byte (`+3 = 0`) on the object handle at
     * `+0x1c` (`param_1[7]`) — the same handle-visibility field this
     * project has ground-truthed elsewhere (`API[543]`, `API[21]`/`[22]`).
     *
     * The tentative "clear_enemy_field_and_hide_linked_object" label is
     * retired: field 0 is not an arbitrary field but the enemy roster's
     * *liveness* flag. FUN_8c0571f4 (API[173]/spawn_enemy) sets it to 1
     * when it hands out a slot, and both the per-frame enemy loop
     * (FUN_8c0582f4) and the alert-level scan (FUN_8c0591ac) gate on
     * `*rec != 0` to decide whether a slot counts at all. Clearing it is
     * a despawn.
     *
     * Corpus fact worth keeping: API[173] has 236 call sites in 55
     * scripts, API[194] has **zero**. The roster only ever grows during
     * play; the only other writer of field 0 anywhere in the ROM is
     * FUN_8c04ad62 (the .ACM cutscene enter/leave path), which saves the
     * flag, deactivates the participating enemies, and restores it on the
     * way out. Verified in both call shapes — a whole-ROM 4-byte-aligned
     * literal scan and a PC-relative bsr/bra scan — so FUN_8c05b990 has
     * exactly one caller. See todo.md (176).
     *
     * No per-enemy AI record is modeled on this port, so pop the value. */
    asb_pop_int(s);
}

static void api_195(asb_script_t *s)   /* [195] FUN_8c0247b0  cancel_enemy_attack */
{
    /* DC: pops 1 int (enemy ref); the 3 field writes (enemy+0x4c40=2,
     * object+0x330=1, object+0x230=1) are fixed constants, no further VM
     * operands. The same two object-relative fields are cleared to 0 by
     * the enemy behavior-class weapon-fire logic when starting an attack
     * cycle (per todo.md), so this reads as "interrupt/cancel the
     * enemy's current attack cycle". Ground-truthed via FUN_8c0247b0. No
     * per-enemy AI record is modeled on this port, so pop the ref to
     * keep the stack balanced (previous stub popped nothing — same bug
     * class as API[397] etc.). */
    asb_pop_int(s);
}

static void api_196(asb_script_t *s)   /* [196] FUN_8c0247ec  init_enemy_type_table */
{
    /* DC: pops 1 int (max type count) and forwards to FUN_8c06bec8,
     * which allocates `_DAT_8c235734` at `count * 0x8644` bytes --
     * **the confirmed enemy TYPE table** (`API[173]`/`spawn_enemy`'s
     * own writeup: "enemies have their own type table, `local_10 *
     * 0x8644 + _DAT_8c235734`") -- and sets `DAT_8c14b3e4`=max count,
     * `DAT_8c14b3e8`=0 (current count). This is the sibling init call
     * to `API[169]`/`init_enemy_system` (which allocates the enemy
     * *instance* table, `DAT_8c14b0bc`, a completely separate
     * allocation) -- together the 2 calls set up both halves of the
     * enemy system: types (this API) and live instances (`API[169]`).
     * 38 real corpus call sites across 38 different scripts (1:1),
     * consistent with a one-time per-level init call. Ground-truthed
     * via FUN_8c0247ec/FUN_8c06bec8. No such enemy-type system exists
     * on this port, so pop shape was already correct (label-only
     * fix). */
    asb_pop_int(s);
}

/* ------------------------------------------------------------------ */
/* Enemy noise alerts (API[197])                                        */
/* ------------------------------------------------------------------ */

/* Where each alerted enemy was told to look.  The DC stores this on the
 * enemy record itself, at +0x4bb4; this port's GameObject has no such
 * field and adding one would mean editing object.h, so it lives here in
 * a side table keyed by object handle -- the same shape several other
 * pools in this file already use.  Declared in asb_level.h rather than
 * asb_vm.h to keep that file untouched. */
#define ASB_ALERT_SLOTS 64

typedef struct {
    int   handle;
    float pos[3];
} asb_alert_entry_t;

static asb_alert_entry_t s_alert[ASB_ALERT_SLOTS];
static int               s_alert_count;

void asb_enemy_alerts_reset(void)
{
    memset(s_alert, 0, sizeof(s_alert));
    s_alert_count = 0;
}

static void alert_store(int handle, const float pos[3])
{
    for (int i = 0; i < s_alert_count; i++) {
        if (s_alert[i].handle == handle) {
            memcpy(s_alert[i].pos, pos, sizeof(s_alert[i].pos));
            return;
        }
    }
    if (s_alert_count >= ASB_ALERT_SLOTS) return;
    s_alert[s_alert_count].handle = handle;
    memcpy(s_alert[s_alert_count].pos, pos, sizeof(s_alert[0].pos));
    s_alert_count++;
}

int asb_enemy_alert_pos(int handle, float out[3])
{
    for (int i = 0; i < s_alert_count; i++) {
        if (s_alert[i].handle != handle) continue;
        if (out) memcpy(out, s_alert[i].pos, sizeof(s_alert[i].pos));
        return 1;
    }
    return 0;
}

/* Which objects count as enemies.  This port has no enemy table and no
 * "is an enemy" flag -- api_368's spawned NPCs are ordinary dynamic AOB
 * objects -- so this reuses exactly the filter object.c's own
 * line-of-sight pass already settled on, and documents the same caveat:
 * an animated non-enemy prop can match it. */
static int alert_is_enemy(const GameObject *obj, int slot, int player_slot)
{
    if (!obj || slot == player_slot) return 0;
    if (!(obj->flags & OBJ_FLAG_ACTIVE) || obj->render_mode == 2) return 0;
    if (obj->flags & OBJ_FLAG_STATIC) return 0;
    if (!obj->aob_model || obj->aob_model->node_count == 0) return 0;
    return 1;
}

/* FUN_8c05ce84's two scans.  `mode == 0` takes FUN_8c05cd38 (flag
 * 0x8000000 on EVERY enemy in range); anything else takes FUN_8c05cbbe
 * (flag 0x20 on the single nearest).  `ignore_los` nonzero skips the
 * segment query, which is the gate both scans share.
 *
 * Three deliberate departures, each because the thing being reproduced
 * does not exist here:
 *   - The flag bits go into hud_radar's per-enemy alert level instead of
 *     enemy+0x114.  This port has no bit-field mailbox, and the one
 *     consumer that reads those bits (FUN_8c058044) is not ported.
 *   - The nearest-enemy election is a real argmin over straight-line
 *     distance.  The DC ranks by enemy+0xd4, the A* WALKING distance --
 *     and its loop is buggy (it compares enemy[0xd4] but assigns from the
 *     A* scratch global, so it is not an argmin at all; see the header
 *     comment).  Reproducing that typo faithfully would be absurd, and
 *     reproducing the intent needs per-enemy A* distances this port does
 *     not keep, so straight-line it is, and it is stated.
 *   - FUN_8c05cd38's second LOS bypass (the ray only runs when
 *     enemy+0xd4 >= 700) has no analogue for the same reason.
 * The +80 chest-height offset on the LOS ray IS the DC's own. */
void asb_alert_enemies_at(const float at[3], float radius, int mode, int ignore_los)
{
    ObjectManager *mgr = objman_get_global();
    if (!mgr || radius <= 0.0f) return;
    int player_slot = asb_get_player_slot();
    float r2 = radius * radius;

    int   best      = -1;
    float best_d2   = 0.0f;
    int   n_alerted = 0;

    for (int i = 0; i < mgr->count; i++) {
        GameObject *obj = mgr->slots[i];
        if (!alert_is_enemy(obj, i, player_slot)) continue;

        float dx = obj->pos[0]-at[0], dy = obj->pos[1]-at[1], dz = obj->pos[2]-at[2];
        float d2 = dx*dx + dy*dy + dz*dz;
        if (d2 > r2) continue;

        if (!ignore_los) {
            float eye[3] = { obj->pos[0], obj->pos[1] + 80.0f, obj->pos[2] };
            if (!asb_line_of_sight(at, eye)) continue;
        }

        if (mode == 0) {
            hud_radar_set_enemy_alert(i, 2);
            alert_store(i, at);
            n_alerted++;
        } else if (best < 0 || d2 < best_d2) {
            best = i; best_d2 = d2;
        }
    }

    if (mode != 0 && best >= 0) {
        hud_radar_set_enemy_alert(best, 2);
        alert_store(best, at);
        n_alerted = 1;
    }

    if (n_alerted > 0)
        fprintf(stderr, "[alert] noise at (%.0f, %.0f, %.0f) r=%.0f %s -> %d enemy(ies)%s\n",
                at[0], at[1], at[2], radius,
                mode == 0 ? "all-in-range" : "nearest",
                n_alerted, ignore_los ? " (LOS ignored)" : "");
}

static void api_197(asb_script_t *s)   /* [197] FUN_8c024814  alert_nearest_enemy_in_range 
     *
     * SHARPENED 2026-08-14 (todo.md (227)) -- there are TWO scans, and a
     * separate argument picks between them. FUN_8c024814 pops
     * int, float, float, float, float, int and calls
     * FUN_8c05ce84(r4 = the FIRST-pushed int, r5 = &pos, r6 = the
     * LAST-pushed int, fr4 = radius). FUN_8c05ce84 branches on r4:
     *     r4 != 0 -> FUN_8c05cbbe   nearest enemy, sets flag 0x20
     *     r4 == 0 -> FUN_8c05cd38   sets 0x8000000 on EVERY enemy in range
     *                               and copies the position to enemy+0x4bb0
     * In the corpus: DECOY.ASB passes 1 (radius 2000) and therefore takes
     * the nearest-enemy path; DSO_GRENADE.ASB (5000/2500) and DSO_MINE.ASB
     * (5000) pass 0 and take the other one.
     *
     * CORRECTION 2026-08-14 (todo.md (228)): the line above used to read
     * "sets 4 or 0x8000000 depending on the target's state category
     * (enemy+0x4c8c)". That was wrong -- FUN_8c05cd38 is now read in full
     * (0x8c05cd38-0x8c05ce70) and has exactly ONE FUN_8c05ddcc call, at
     * 0x8c05ce52, with an unconditional r5 = 0x08000000. The 4/0x8000000
     * branch belongs to FUN_8c0de4aa; the two got conflated in prose.
     *
     * r6 IS `ignore_los`, now proven rather than guessed: both scans carry
     * the identical `tst r6,r6 ; bf <past the ray>` gate around the
     * FUN_8c046e96 .ACT segment query (0x8c05cc56 / 0x8c05cdb0). Nonzero
     * skips the line-of-sight check. FUN_8c05cd38 has a second bypass:
     * the ray only runs when enemy+0xd4 >= 700.0f.
     *
     * FUN_8c05cbbe's query record asks for category mask 0x40 ("Sound")
     * at rec+0x28, uses SQUARED distance (FUN_8c01155a, fipr fv0,fv0 with
     * w=0) against radius*radius, and after picking the winner snaps the
     * stored target Y to enemy_y + 80 when the noise is within +/-100 of
     * the enemy's own height -- the same +80 chest-height convention as
     * FUN_8c05da66/API[616].
     *
     * The 0x20 flag is CONSUMED (todo.md (228)): FUN_8c058044(mask, pos)
     * tests (enemy[0x110] | enemy[0x114]) & mask against a caller-supplied
     * mask register, and one of its two call sites (0x8c05826a) passes
     * exactly 0x20. It elects a single enemy and then clears the mask bits
     * from every OTHER enemy -- only one guard reacts per noise.
     *
     * WHICH guard, exactly (todo.md (229)): the election ranks candidates by
     * enemy+0xd4, which is now identified rather than guessed -- it is the
     * A* WALKING distance from that enemy to the hero, written in exactly
     * one place (FUN_8c058dcc @0x8c058fb4) from the A*'s own output global
     * _DAT_8c189ed4, and refreshed round-robin once every 8 frames per
     * enemy (gate: ((enemy[0x8]+4) mod 8) == (*0x8c14b62c & 7)). No path ->
     * 9999999.0f. So the intended rule is "the guard who can actually WALK
     * to Jack fastest investigates", not "the nearest by line of sight",
     * and FUN_8c058044's r5 (the noise position) is dead because the metric
     * never needed it.
     *
     * ...except the loop does not implement that rule. The comparison reads
     * enemy[0xd4], but the running best is assigned from *0x8c189ed4 -- the
     * A*'s scratch global, i.e. whichever enemy the round-robin happened to
     * re-path this frame. Confirmed in both the opcodes (0x8c0580aa-
     * 0x8c0580bc) and Ghidra's C ("uStack_14 = _DAT_8c189ed4;" against
     * "piVar1[0x35]"). Net effect: not an argmin. This is an original-game
     * defect, recorded here so the port does not "faithfully" reproduce a
     * typo -- if this is ever wired up, implement the argmin.
     */
{
    /* CONFIRMED (todo.md's "Alert propagation between enemies" row,
     * Follow-up 6): FUN_8c024814 forwards through FUN_8c05ce84 into
     * FUN_8c05cbbe, which scans every active enemy, computes distance to
     * a target position, and keeps only the single NEAREST enemy inside
     * a radius-squared threshold -- optionally LOS-gated via the real
     * .ACT/BSP segment query (skipped when one flag arg is nonzero).
     * If any enemy qualified, calls FUN_8c05ddcc(enemy, 0x20) -- the
     * same alert-flag setter as the direct enemy-to-enemy Alert_others
     * subgoal, confirming 0x20 is a real distinct bit on that field.
     * Real signature: alert_nearest_enemy_in_range(pos, radius,
     * ignore_los) -- exact arg-to-parameter mapping across the
     * FPU-paired-single wrapper chain not pinned to the letter, but the
     * algorithm is unambiguous. No enemy-alert system exists on this
     * port yet; pop order unchanged. */
    int32_t ignore_los = asb_pop_int(s);
    float   radius     = asb_pop_float(s);
    float   z          = asb_pop_float(s);
    float   y          = asb_pop_float(s);
    float   x          = asb_pop_float(s);
    int32_t mode       = asb_pop_int(s);
    float   at[3] = { x, y, z };
    asb_alert_enemies_at(at, radius, mode, ignore_los);
}

static void api_198(asb_script_t *s)   /* [198] FUN_8c024878  set_enemy_effect_handle(value, enemy) (tentative) */
{
    /* DC: pops 2 ints (value, enemy ref), forwards to the already-
     * documented particle-effect family (FUN_8c0e61c0) applied at
     * enemy+0x8c — the same field zeroed by several behavior-class setup
     * functions, likely a particle/visual-effect handle setter. Ground-
     * truthed via FUN_8c024878. No particle system exists on this port
     * to drive, so pop the 2 values to keep the stack balanced (previous
     * stub popped nothing — same bug class as API[397] etc.). */
    asb_pop_int(s);
    asb_pop_int(s);
}

static void api_199(asb_script_t *s)   /* [199] FUN_8c0248b0  register_entity */
{
    /* DC: (ref name, int handle) → no push; registers in global entity table */
    const char *name = asb_pop_str(s);
    int         handle = asb_pop_int(s);
    asb_entity_registry_set(name, handle);
}

static void api_200(asb_script_t *s)   /* [200] FUN_8c0248e4  get_enemy_field_while_timer_active(enemy) (tentative) */
{
    /* DC: pops 1 int (enemy ref); reads a countdown/timer field at
     * enemy+0x10, and while it's still active (positive) pushes
     * enemy+0x4c8c, otherwise pushes -1 — a "get X only while timer Y is
     * running" pattern. Ground-truthed via FUN_8c0248e4. No per-enemy AI
     * record is modeled on this port, so pop the ref and push the -1
     * "timer not running" sentinel (previous stub did neither — same bug
     * class as API[397] etc.). */
    asb_pop_int(s);
    asb_push_int(s, -1);
}

static void api_201(asb_script_t *s)   /* [201] FUN_8c024928  get_global_state_mode (tentative, low confidence) */
{
    /* DC: takes no VM operand at all — pushes a global (`_DAT_8c235594`)
     * directly. This global is read/written far more broadly than
     * expected for an "enemy-type-table companion field" (the previous
     * guess): 14 different functions across enemy AI, the room-unlock
     * system (`FUN_8c06ed68`, itself referenced from the confirmed
     * room-field cluster), and other gameplay systems all branch on it
     * against small constants (`0`, `1`, `2`, `3`), consistent with a
     * general small-enum game/world state mode distinct from the
     * already-confirmed `API[224]`/`set_game_mode`. Exact meaning not
     * disambiguated this pass — flagged low confidence. 6 real corpus
     * call sites. Ground-truthed via FUN_8c024928.
     *
     * IDENTIFIED 2026-08-06: it is the **global alert level**, 0..3.
     * FUN_8c0591ac recomputes it every frame as the max of each active
     * enemy's own alert field (enemy+0x48c8) and dispatches on
     * cmp/eq #1/#2/#3 immediately after storing it; the same number drives
     * the adaptive combat music and the radar's WARNING/DANGER overlay,
     * which indexes its three-object model as `(value - 1) * 4`. See
     * hud_radar.c's g_alert and todo.md (96).
     *
     * Nothing in this port raises it yet — the per-enemy field is not
     * modelled — but reading it through the radar's accessor at least makes
     * script and HUD agree on one value instead of a hardcoded 0. */
    asb_push_int(s, hud_radar_get_alert());
}

static void api_202(asb_script_t *s)   /* [202] set_enemy_ai_override_flag (tentative, corrected) — FUN_8c024948 */
{
    /* CORRECTION (2026-07-22, corpus-usage ranking sweep round 3): the
     * earlier "likely a small per-difficulty or per-faction stat array"
     * guess is superseded — traced all 4 slot offsets against their real
     * consumers and they are NOT a parallel stat array, they're 4
     * independent boolean/override gates each read by a DIFFERENT piece
     * of per-frame enemy-AI update code (enemy struct stride `0x4d3c`,
     * confirmed via `FUN_8c067c94` against the confirmed live-enemy
     * table `DAT_8c14b0bc`): `enemy+0x4d14` is checked at the very top
     * of the large per-frame combat/targeting updater `FUN_8c05b28c` —
     * when set, that enemy's ENTIRE update body is skipped this frame
     * ("AI frozen" flag); `enemy+0x4d18` gates a velocity-decay/reset
     * step in 2 movement functions (`FUN_8c05b70a`/`FUN_8c05b1f4`,
     * alongside an unrelated global `DAT_8c14ada8`); `enemy+0x4d1c` and
     * `enemy+0x4d20` both gate parts of the aim/targeting function
     * `FUN_8c0ddda4` (a predictive lead-shot calculation using the
     * confirmed delta-time global `DAT_8c147b38`). Reads as a generic
     * "set enemy AI override flag #N" setter used to freeze/unfreeze or
     * restrict enemy behavior during a scripted sequence — fits the
     * corpus data extremely well: all 13 real call sites are
     * concentrated in a SINGLE script, `S01_04_MOVIE.ASB` (the confirmed
     * VR-training/movie level), exactly what a script would do to
     * freeze then selectively re-enable movement/aim for staged/
     * choreographed enemies during a cutscene-driven training sequence.
     * Ground-truthed via FUN_8c024948/FUN_8c05b28c/FUN_8c05b70a/
     * FUN_8c0ddda4/FUN_8c067c94. No per-enemy AI record is modeled on
     * this port, so pop the 3 values to keep the stack balanced
     * (previous stub popped nothing — same bug class as API[397] etc.). */
    asb_pop_int(s);
    asb_pop_int(s);
    asb_pop_int(s);
}

static void api_203(asb_script_t *s)   /* [203] FUN_8c0249c0  damage_enemy(enemy, amount, _, _) */
{
    /* RELABELED 2026-08-15, todo.md (244). The old name `move_to_target`
     * carried no comment and no evidence -- it was a guess, and it was wrong.
     *
     * Ground truth, FUN_8c0249c0 read end to end: it pops four values (int,
     * int, float, int), DISCARDS the first two entirely, and calls
     * FUN_8c05b1f4(enemy = 4th pop, damage = 3rd pop). In script push order
     * that is (enemy, amount, ignored, ignored).
     *
     * FUN_8c05b1f4(enemy, float amount) is the engine's enemy-damage
     * primitive -- the writer that had been missing since (242):
     *
     *     if (*(int*)0x8c14ada8)   return;    // global damage-disable gate
     *     if (enemy+0x4d18)        return;    // per-enemy invulnerability
     *     ... branch on aiobj+0x28 (the behaviour class -- bosses differ) ...
     *     enemy+0x10 -= amount;               // 0x8c05b244..0x8c05b252
     *     if (!(enemy+0x10 > 0.0f)) {
     *         ... under two conditions clamp to 1.0f instead ...
     *         else FUN_8c05dd9c(enemy, 0x8);  // raise the Died bit
     *     }
     *
     * enemy+0x10 is the enemy's health, reset from .PPF tag 2 at spawn --
     * see AGENTS.md's Enemy Profile Format section and todo.md (243).
     *
     * Two corpus call sites: SXX_LAB_DOME_BOSS/SCRIPT/ADAM_ARMOR_BODY.ASB and
     * SXX_LAB_ELEVATOR/SCRIPT/SXX_LAB_ELEVATOR.ASB -- i.e. scripted damage in
     * the Adam boss fight, the same encounter whose ADAM_ARMOR.ASB raises the
     * LosingArmor condition bit (todo.md (242)).
     *
     * Not implemented: this port has no enemy health field. The pop shape was
     * already correct, so this is a label + documentation fix only. */
    asb_pop_int(s);       /* ignored by the DC handler */
    asb_pop_int(s);       /* ignored by the DC handler */
    asb_pop_float(s);     /* damage amount */
    asb_pop_int(s);       /* enemy */
}

static void api_204(asb_script_t *s)   /* [204] get_enemy_by_name(name_ref) -> enemy_ptr — FUN_8c024a08 -> FUN_8c05ced6 */
{
    /* DC: pops 1 ref (name_ref), forwards it to FUN_8c05ced6, which
     * linearly scans the confirmed enemy table (`DAT_8c14b0bc`/
     * `DAT_8c14b0cc`, `0x4d3c`-byte stride — the exact table
     * `API[616]`'s global-alert broadcast and the enemy-type-config
     * cluster already ground-truthed elsewhere iterate), comparing each
     * enemy's name field (`enemy+0x4c80`) against `name_ref` via the
     * confirmed string-compare `FUN_8c0dd3a4`. Returns the matching
     * enemy record pointer, or logs `"Enemy name not found: %s"` and
     * returns 0 if none match. Pushes 1 int result. Ground-truthed via
     * FUN_8c024a08 -> FUN_8c05ced6. No per-enemy AI record is modeled on
     * this port, so push a 0 sentinel (previous stub did neither — same
     * bug class as API[397] etc.). */
    asb_pop_ref(s);
    asb_push_int(s, 0);
}

static void api_205(asb_script_t *s)   /* [205] FUN_8c024a3c  configure_enemy_type_stats */
{
    /* DC: pops 6 ints (5 stat values + an enemy TYPE index, not an
     * object ref), writes into the enemy type table
     * (type_idx*0x8644 + _DAT_8c235734) at offsets +0x18 (float),
     * +0x1c (a computed ratio of 2 of the popped ints, defaulting via a
     * fixed constant), +0x34 (defaults to 1 if the popped value is 0),
     * +0x50, and +0x54 — extending the previously-known enemy-type-table
     * field map (candidates: health, movement-speed multiplier, aggro
     * range — not individually confirmed). Ground-truthed via
     * FUN_8c024a3c. This port has no parsed enemy-type-descriptor table,
     * so pop the 6 values to keep the stack balanced (previous stub
     * popped nothing — same bug class as API[397] etc.). */
    for (int i = 0; i < 6; i++) asb_pop_int(s);
}

/* The blast falloff transcribed from FUN_8c06fb7c at 0x8c06fc8c..0x8c06fcb6.
 * Full damage inside `inner`, zero at or beyond `outer`, linear between.  The
 * caller applies the DC's own 30.0 floor -- it lives in the caller there too,
 * not in this arithmetic. */
static float asb_blast_damage(float d, float inner, float outer, float max_damage)
{
    if (d >= outer)  return 0.0f;
    if (d <  inner)  return max_damage;
    if (outer <= inner) return max_damage;         /* guard the DC never needs */
    return max_damage * (outer - d) / (outer - inner);
}

static void api_206(asb_script_t *s)   /* [206] trigger_area_hazard_check(a, b, c, type_mask) (tentative) — FUN_8c024ad8 -> FUN_8c06ffbc */
{
    /* DC: pops 1 int, 6 floats, then 1 int (type_mask), forwards them to
     * FUN_8c06ffbc, which dispatches by bit on type_mask to up to 3
     * sibling functions: bit 0x1 -> FUN_8c06fb7c (confirmed: raycasts
     * via FUN_8c046e96 and, on a clear hit, applies damage straight to
     * the fixed player-context struct 0x8c2e1a14 through FUN_8c10e8b6 —
     * the same damage/death chain traced this session, see todo.md's HP-
     * investigation "Follow-up 7"). Follow-up 8 traced the other 2 bits:
     * bit 0x2 -> FUN_8c06f978 iterates the enemy slot table (the same
     * one API[173]/spawn_enemy uses), filters to "hittable" enemies in
     * range/LOS, and — unlike the player path — dispatches script event
     * 0x1d to each hit enemy's own linked-script array (obj+0x18c/
     * +0x1e0, the same fields API[15]/link_script already writes) via
     * the confirmed ASB interpreter FUN_8c0dc278, instead of touching
     * any numeric HP field. bit 0x4 -> FUN_8c06fd20 does something
     * structurally similar against a broader object registry (flag bits
     * 0x1000|0x2000, explicitly excluding the player), applies what
     * looks like a physics knockback impulse, and also ends in the same
     * event-0x1d dispatch — likely covers destructible props/dynamic
     * objects, not just enemies. **Real architectural asymmetry, not an
     * oversight**: the player takes damage through a direct numeric
     * primitive, while enemies/props are notified via a generic script
     * event and decide their own reaction (die/flee/ragdoll/etc.) —
     * consistent with how much more script-driven enemy behavior is
     * elsewhere in this codebase. So this API is a **script-callable
     * "check one or more hazard conditions in an area, hit the player
     * directly and/or notify nearby enemies/props via script event"**
     * primitive, called by every grenade/mine in the game.
     * Ground-truthed via FUN_8c024ad8 -> FUN_8c06ffbc -> FUN_8c06fb7c/
     * FUN_8c10e8b6/FUN_8c102c98 (bit 0x1) and FUN_8c06f978/FUN_8c06fd20
     * -> FUN_8c0dc278 (bits 0x2/0x4). **Corpus-confirmed real usage**: scanned
     * every AHF's ASB scripts for `CALL_API 206` (191 hits across the
     * corpus) — every single call site is in `DSO_GRENADE.ASB` or
     * `DSO_MINE.ASB`, matching the already-known `h_grenade`/`h_mine`
     * items exactly — i.e. this is each explosive's real "check blast
     * radius against the player, apply damage" script call. Not
     * implemented (no player HP field exists on this port yet). Pop the
     * correct 8-value shape (previous stub already had this right —
     * comment/label-only fix). 
     *
     * ARGUMENT FORM RESOLVED 2026-08-19 (todo.md (260)).  Entry (259)
     * left this as an open question: the comment above says "1 int, 6
     * floats, 1 int", while `tools/sh4_disasm.py --signature` reports the
     * target as `int=r4,r5,r6 flt=fr4,fr5,fr6`.  Both are right, and the
     * apparent contradiction is the answer -- **r5 is a POINTER to a vec3
     * built on the wrapper's own stack**, not a scalar.  Disassembling
     * FUN_8c024ad8 shows exactly where each popped value lands:
     *
     *   pop1 -> @r15+0  -> r6   the bitmask
     *   pop2 -> @r15+8  -> fr6
     *   pop3 -> @r15+12 -> fr5
     *   pop4 -> @r15+16 -> fr4
     *   pop5 -> @r15+28  }
     *   pop6 -> @r15+24  }-> r5 = &@r15[20], i.e. the vec3 {x,y,z}
     *   pop7 -> @r15+20  }
     *   pop8 -> @r15+4  -> r4   an int, role not established
     *
     * FUN_8c06ffbc's prologue confirms r6 is the mask (`tst #2,r0` on it)
     * and re-issues fr4/fr5/fr6 unpermuted to both branch targets.
     *
     * The three floats then name themselves, from the damage arithmetic
     * at 0x8c06fc8c..0x8c06fcb6 (player branch, bit 0x1):
     *
     *   d = distance(blast_pos, hero_pos)      FUN_8c011526, hero at
     *                                          0x8c2e1a64
     *   if (d >= fr5)          -> return, no damage at all
     *   if (d <  fr4)          -> damage = fr6
     *   else                      damage = fr6 * (fr5 - d) / (fr5 - fr4)
     *   if (damage > 30.0f)    -> apply via FUN_8c10e8b6
     *
     * So **fr4 = inner radius, fr5 = outer radius, fr6 = maximum damage**,
     * a textbook linear blast falloff with a hard 30.0 floor below which
     * nothing is applied at all.  The enemy branch (bit 0x2,
     * FUN_8c06f978) gates on the same fr5 through the same distance
     * helper, which is a second independent confirmation of that one.
     *
     * The corpus agrees: DSO_GRENADE passes inner=200, outer=500 and
     * damage=40 or 70 depending on an event argument -- the only value
     * that differs between its two call sites -- and DSO_MINE passes the
     * same 70 with its radii computed at runtime.  Every call site in the
     * game passes mask=7, i.e. all three branches at once.
     *
     * IMPLEMENTED, in part.  Bit 0x1 computes the real damage number but
     * has nowhere to put it: there is still no player HP field on this
     * port (`max_health` exists only in `.PPF` enemy profiles), so the
     * value is reported rather than applied.  Bits 0x2/0x4 ARE wired: the
     * DC notifies each hit enemy/prop by firing script event 0x1d into
     * its own linked-script array, and that array plus its dispatch have
     * existed here since API[15] and API[44].  Not reproduced: the
     * line-of-sight check (FUN_8c046e96 against the `_dec` tree) and the
     * knockback impulse on bit 0x4. */
    int   mask       = asb_pop_int(s);
    float max_damage = asb_pop_float(s);
    float outer      = asb_pop_float(s);
    float inner      = asb_pop_float(s);
    float bz         = asb_pop_float(s);
    float by         = asb_pop_float(s);
    float bx         = asb_pop_float(s);
    int   src        = asb_pop_int(s);
    (void)src;

    if (outer <= 0.0f) return;

    if (mask & 0x1) {
        GameObject *hero = asb_resolve_obj(g_asb_player_slot);
        if (hero) {
            float dx = hero->pos[0] - bx, dy = hero->pos[1] - by, dz = hero->pos[2] - bz;
            float d  = sqrtf(dx*dx + dy*dy + dz*dz);
            float dmg = asb_blast_damage(d, inner, outer, max_damage);
            /* The 30.0 floor is the DC's, and it lives in the caller there
             * too (0x8c06fcbe), not inside the falloff arithmetic. */
            if (dmg > 30.0f) {
                float left = player_hp_damage(dmg);
                fprintf(stderr, "[asb] blast: player at d=%.0f takes %.1f, %.1f/%.1f left\n",
                        (double)d, (double)dmg, (double)left, (double)player_hp_max());
            }
        }
    }

    if (mask & 0x6) {
        ObjectManager *mgr = objman_get_global();
        int notified = 0;
        for (int i = 0; mgr && i < mgr->count; i++) {
            GameObject *o = mgr->slots[i];
            if (!o || !(o->flags & OBJ_FLAG_ACTIVE)) continue;
            if (o == asb_resolve_obj(g_asb_player_slot)) continue;   /* bit 0x4 excludes the player */
            if (o->linked_script_count <= 0) continue;
            float dx = o->pos[0] - bx, dy = o->pos[1] - by, dz = o->pos[2] - bz;
            float d  = sqrtf(dx*dx + dy*dy + dz*dz);
            if (d >= outer) continue;
            for (int k = 0; k < o->linked_script_count; k++) {
                int slot = o->linked_scripts[k];
                if (g_asb_manager && slot >= 0 && slot < g_asb_manager->count &&
                    g_asb_manager->scripts[slot])
                    asb_script_dispatch(g_asb_manager->scripts[slot], 0x1d, 0, 0);
            }
            notified++;
        }
        if (notified)
            fprintf(stderr, "[asb] blast at (%.0f,%.0f,%.0f) r=%.0f: event 0x1d to %d object(s)\n",
                    (double)bx, (double)by, (double)bz, (double)outer, notified);
    }
}

static void api_207(asb_script_t *s)   /* [207] register_ui_object_marker(key, ...) (tentative) — FUN_8c024b58 -> FUN_8c0c34f4 */
{
    /* DC: pops 5 floats then 2 ints (7 total), forwards them to
     * FUN_8c0c34f4 — an **upsert** into a keyed, growable table
     * (`DAT_8c151c74` count, `0x1c`-byte stride, base `-0x73da0d9c`):
     * scans for an entry whose key matches, updating 3 fields in place
     * if found, else appending a new 4-field record. This is the exact
     * table `API[208]`/`[281]` (`FUN_8c0c3624`, the confirmed remove-by-
     * key counterpart) removes entries from, and `API[280]` below acts
     * on using the confirmed "current UI object" global (`_DAT_8c18af24`,
     * `API[279]`/`set_current_ui_object`) as the key — together reading
     * as a **UI-selectable-object marker/highlight registry** (candidate:
     * on-screen 3D position markers for selectable puzzle/interface
     * objects). No return value. Ground-truthed via FUN_8c024b58 ->
     * FUN_8c0c34f4. Pop the correct shape (previous stub popped nothing —
     * same bug class as API[397] etc.); no such registry exists on this
     * port. */
    asb_pop_float(s); asb_pop_float(s); asb_pop_float(s);
    asb_pop_float(s); asb_pop_float(s);
    asb_pop_int(s); asb_pop_int(s);
}

static void api_208(asb_script_t *s)   /* [208] unregister_ui_object_marker(key) (tentative) — FUN_8c024bdc -> FUN_8c0c3624 */
{
    /* DC: pops 1 int (key), forwards it to FUN_8c0c3624 — the remove-by-
     * key counterpart of `API[207]`/`register_ui_object_marker`'s upsert:
     * finds the matching entry in the same `0x1c`-stride keyed table and
     * shifts every later entry down to fill the gap. No return value.
     * Ground-truthed via FUN_8c024bdc -> FUN_8c0c3624. Pop the value
     * (previous stub popped nothing — same bug class as API[397] etc.);
     * no such registry exists on this port. */
    asb_pop_int(s);
}

static void api_209(asb_script_t *s)   /* [209] FUN_8c024bfa  reset_bike_vehicle_singleton (tentative, corrects an earlier unverified "load_resource" guess) */
{
    /* DC: thin wrapper into FUN_8c0f963c, a 2-line function that
     * unconditionally zeroes _DAT_8c2e156c -- already confirmed
     * elsewhere in this project as the bike-vehicle singleton
     * config-block pointer. FUN_8c0f963c never uses its passed-through
     * argument, and its other 2 real callers (the confirmed cold-boot/
     * heap-init function and the confirmed full game/level-reset
     * function) both call it with no argument -- confirming the
     * "argument" Ghidra shows here is a discarded self-script-pointer
     * artifact, not a real popped VM operand. No pop/push shape change:
     * the existing empty shape is correct. No bike-vehicle singleton
     * exists on this port, so this stays a no-op. */
    (void)s;
}

static void api_210(asb_script_t *s)   /* [210] FUN_8c024c1c  set_ik_solver_target_override(x,y,z) (tentative) */
{
    /* DC: pops 3 floats, scales each by a fixed constant, and writes them
     * into _DAT_8c2e167c/1680/1684 — the same 3-vector also written
     * internally by FUN_8c044854 (a 10-iteration IK/ragdoll physics
     * solver) for the "currently tracked" object — likely a debug/
     * scripted override for that solver's target. Ground-truthed via
     * FUN_8c024c1c (todo.md's "Block 1 tail cleanup" find). No IK/
     * ragdoll solver exists on this port, so pop the 3 values to keep
     * the stack balanced (previous stub popped nothing — same bug class
     * as API[397] etc.). */
    asb_pop_float(s); asb_pop_float(s); asb_pop_float(s);
}

/* Backs the API[211]/[212] get/set pair. Degrees, matching the config
 * file's fov_degrees convention. Defaults to the configured FOV so a
 * script that only ever calls get_cam_fov() sees a sane starting value. */
static float g_asb_cam_fov_deg = 60.0f;

static void api_211(asb_script_t *s)   /* [211] FUN_8c024c70  set_scene_scalar_8c2e1584 (label unevidenced) */
{
    /* The "set_cam_fov" label was never evidenced -- todo.md's own deep
     * re-pass 14 filed FUN_8c024c70 and its sibling FUN_8c024cb0 as
     * "near-identical single-value scene-parameter setters (globals
     * _DAT_8c2e1584/_DAT_8c2e169c), none individually named", and the name
     * appeared later anyway. All the DC does is store one popped float into
     * `_DAT_8c2e1584`. API[212] reads the same global back.
     *
     * What that global is used for, from its readers: FUN_8c0c9930 and
     * FUN_8c0b0d28 both **reset it to 0** while re-pointing the camera
     * (FUN_8c032a72(0), `_DAT_8c2e1570`, `DAT_8c148cf8`), FUN_8c0a31c8
     * multiplies it with the adjacent `_DAT_8c2e1544`, and FUN_8c041a5c /
     * FUN_8c0ca0d4 clamp it against a limit. Camera-adjacent, yes; a
     * vertical FOV in degrees, no -- a value that is zeroed whenever the
     * camera is reactivated and then multiplied by a neighbour reads as a
     * zoom/offset factor, and all 24 API[212] sites feed `JMP_IF_Z`, i.e.
     * they only ask whether it is zero.
     *
     * CORRECTED 2026-07-31: this used to write `cam->target_fov` directly,
     * converting the value as if it were degrees. With the DC's own reset
     * value that is `target_fov = 0` -- a degenerate projection -- off a
     * label nobody had evidence for. All 6 call sites pass a computed float
     * (`DEREF_FLT`), so there is not even a literal to sanity-check it
     * against. Now plain storage, so API[212] still round-trips and its
     * zero-tests stay correct, without steering the camera on a guess. */
    g_asb_cam_fov_deg = asb_pop_float(s);
}

static void api_212(asb_script_t *s)   /* [212] FUN_8c024c8a  get_scene_scalar_8c2e1584 */
{
    /* Reads back what API[211] stored. 24 corpus call sites, every one of
     * them feeding JMP_IF_Z. Ground-truthed via FUN_8c024c8a. */
    asb_push_float(s, g_asb_cam_fov_deg);
}

static void api_213(asb_script_t *s)   /* [213] show_bike_speedo_hud (tentative, confirmed) — FUN_8c024cd0 */
{
    /* DC: pops 1 int, sets DAT_8c14883c (via FUN_8c02fe3c/FUN_8c02fe40),
     * gating a Counter30-font numeric HUD digit renderer (FUN_8c030038)
     * that only draws when that flag is set *and* the current game mode
     * (FUN_8c073980()) is 6. Confirmed via string literals embedded
     * directly next to FUN_8c030038 in 1ST_READ.BIN's rodata:
     * "Counter30"/"Font_EstileSmall"/"Font_EstileOut" (widget/font
     * names) plus label strings "GEAR", "KMH", and a "%d" format — i.e.
     * this literally renders a multi-digit "GEAR"/"KMH" speedometer
     * readout, confirming the earlier "lap-counter/score toggle" guess
     * as specifically a bike-race speedometer/gear-indicator HUD
     * show/hide flag. 21 real corpus call sites, 21 different scripts,
     * heavily concentrated in the LICENCE_*01-style bike-race license
     * test scripts — matches perfectly (game mode 6 = the bike-race
     * minigame, see todo.md's "Checkpoint / autosave" row). Ground-
     * truthed via FUN_8c024cd0/FUN_8c030038. No bike-minigame HUD exists
     * on this port, so pop the value to keep the stack balanced
     * (previous stub popped nothing — same bug class as API[397] etc.). */
    asb_pop_int(s);
}

static void api_214(asb_script_t *s)   /* [214] FUN_8c024cb0  set_global_8c2e169c (tentative, low confidence) */
{
    /* DC: pops 1 float, writes it into an isolated global
     * (_DAT_8c2e169c) with no other reader anywhere in the corpus —
     * write-only, purpose unclear. Ground-truthed via FUN_8c024cb0.
     * Pop the value (previous stub popped nothing — same bug class as
     * API[397] etc.). */
    asb_pop_float(s);
}

static void api_215(asb_script_t *s)   /* [215] FUN_8c024d00  init_bike_vehicle */
{
    /* DC: pops 1 int (object ref), forwards it into
     * FUN_8c0caad8 -> FUN_8c0f9654(obj, &DAT_8c2e156c) — the concrete
     * bike/motorcycle vehicle initializer, entry point of the
     * "Race_Setup"/"Bike_RSCHECK" racing minigame: sets up 8 surface-
     * dependent particle emitters, resolves 10 named sub-object bones
     * (Breaklight/Headlight halos, fenders, wheels, Handle), and writes
     * a block of vehicle physics tuning constants. Ground-truthed via
     * FUN_8c024d00 (todo.md's "Block 1 tail cleanup" find). No vehicle/
     * bike subsystem exists on this port — building one is a dedicated
     * future project, not a quick win — so pop the ref to keep the
     * stack balanced (previous stub popped nothing — same bug class as
     * API[397] etc.). */
    asb_pop_int(s);
}

static void api_216(asb_script_t *s)   /* [216] add_track_attach_node_type0 (tentative) — FUN_8c024d28 -> FUN_8c0e6768 -> FUN_8c0e6650 */
{
    /* DC: pops (int, int, float, float, float, int) — byte-for-byte
     * structurally identical wrapper to API[217] below, differing only
     * in which sibling helper it calls at the end (FUN_8c0e6768 here vs
     * FUN_8c0e67a8 there). Both forward to FUN_8c0e6650(container_obj),
     * a fixed 0x24-byte pool-allocator that appends a new node onto an
     * intrusive linked list rooted at the container object's `+0x1bc`
     * field; the only difference between the 2 siblings is the node's
     * leading type tag (`*puVar1 = 0` here, `=1` for API[217]) — 2
     * distinct attachment-node "kinds" on the same per-object list.
     * `FUN_8c0e6650`/`_6768`/`_67a8` have NO other callers anywhere in
     * the binary besides these 2 ASB opcodes — this list system is
     * exclusively ASB-driven. Confirmed maintenance code
     * (`FUN_8c0e69a8`) walks the confirmed global object array
     * (`_DAT_8c270df8`/`_dfc`) and auto-frees every node on a
     * destroyed/pending-removal object's list — real cleanup-on-despawn
     * behavior. A 3rd sibling node type (`2`, NOT created by API[216]/
     * [217]) is created by different, currently-unlabeled functions and
     * ties into the confirmed live-enemy table via `FUN_8c05b92a`
     * (API[26]'s target) on removal — evidence the same generic list
     * machinery is reused for at least one clearly different purpose
     * elsewhere in the engine, so don't assume type 0/1 share type 2's
     * semantics. Positionally sits in a tight vehicle/bike cluster
     * (API[211]-[215] camera-FOV/bike-init, then 216/217, then
     * API[218]/`load_collision_resource`), and corpus data corroborates
     * this: API[216] concentrates in `S22_GS_AS.ASB`, API[217] in its
     * companion `S22_GS.ASB` (Gas Station level) — plausibly course/
     * checkpoint markers attached to an active vehicle/track object, but
     * this is INFERENCE, not confirmed by any string literal (none found
     * in this chain) — the exact destination of the 3 popped floats is
     * also not confirmed (the node-finalize step calls `FUN_8c123e20`,
     * an unresolved indirect-jump-table call in the decompile). 16 real
     * corpus call sites across 4 scripts. Ground-truthed via
     * FUN_8c024d28/FUN_8c0e6768/FUN_8c0e6650/FUN_8c0e69a8. No such
     * attachment-node system exists on this port, so the existing pop
     * shape is already correct (label-only fix). */
    asb_pop_int(s);
    asb_pop_int(s);
    asb_pop_float(s);
    asb_pop_float(s);
    asb_pop_float(s);
    asb_pop_int(s);
}

static void api_217(asb_script_t *s)   /* [217] add_track_attach_node_type1 (tentative) — FUN_8c024d88 -> FUN_8c0e67a8 -> FUN_8c0e6650 */
{
    /* DC: identical shape/mechanism to API[216] above, just the sibling
     * node-type-1 variant (`*puVar1 = 1`). 17 real corpus call sites
     * across 4 scripts, e.g. S22_GS.ASB (Gas Station level). See
     * API[216] above for the full shared-subsystem writeup. Ground-
     * truthed via FUN_8c024d88/FUN_8c0e67a8/FUN_8c0e6650. No such
     * attachment-node system exists on this port, so the existing pop
     * shape is already correct (label-only fix). */
    asb_pop_int(s);
    asb_pop_int(s);
    asb_pop_float(s);
    asb_pop_float(s);
    asb_pop_float(s);
    asb_pop_int(s);
}

static void api_219(asb_script_t *s)   /* [219] FUN_8c024de8  register_carrier_volume(object, radius, height) */
{
    /* DC: pops 2 floats + 1 int and appends them to three parallel global
     * arrays (0x8c2079e0 / 0x8c207a08 / 0x8c207a30) via a running counter
     * (DAT_8c148cb4), through the registrar FUN_8c03f760. The counter is
     * reset by the per-level full-reset FUN_8c094e6c, so the registry is
     * per level and holds at most 10 entries.
     *
     * RESOLVED 2026-08-11 (todo.md (164)) -- the previous comment had the
     * argument order wrong (it is *not* (x, y, id): the int is an object
     * handle, and it lands in the *first* array) and called the purpose
     * "unclear". The consumer is FUN_8c03f7ac, run once per active enemy
     * and once on the possessed player every frame by FUN_8c03fb08. Its
     * entire body sits inside a loop over this registry, so it does
     * nothing at all when the registry is empty -- and the registry is
     * filled from exactly 3 call sites in the whole 456-file .ASB corpus,
     * all in SXX_LAB_ELEVATOR:
     *
     *     API[219](get_object_by_gamedata_id(42|43|44), 200.0, 480.0)
     *
     * i.e. three AGD DYNO objects plus a radius and a height. For each
     * registered volume the consumer computes a delta, rotates it into
     * world space (FUN_8c09aee0) and adds it to the character's matrix
     * (FUN_8c01113e on obj+8), its position field (obj+0x50) and then
     * either the three hero-position mirrors (&DAT_8c2e1a64,
     * _DAT_8c2e1a38+0x50, 0x8c2e1a48) when FUN_8c05b92a says "not an
     * enemy", or the enemy record's own position fields. That mirror
     * triple is the exact same idiom the confirmed bike-to-hero sync
     * uses -- the signature of "something other than the character moved
     * it". So this is an elevator / moving-platform carry volume.
     *
     * Proven: the registry, its single registrar, its single consumer,
     * the consumer's call domain, the 3 corpus call sites and their
     * literal arguments, and that the whole consumer body is inside the
     * loop. NOT read: the consumer's inner while-loop, which is what
     * actually derives the delta from the registered object's geometry
     * (it lazily builds a vertex cache via FUN_8c0cd668 first) -- so
     * "radius, height" is the shape of the two floats, not a verified
     * meaning.
     *
     * Not modelled on this port; pop the 3 values to keep the stack
     * balanced (pop order was already correct). */
    asb_pop_float(s);
    asb_pop_float(s);
    asb_pop_int(s);
}

static void api_220(asb_script_t *s)   /* [220] FUN_8c024ea4  load_collision_tree_primary */
{
    /* DC: pops 2 refs, builds a path via FUN_8c124784 into a 256-byte
     * stack buffer, and calls **FUN_8c043124** -- confirmed via its
     * own real error string, `"Too many nodes in CollisionTree..."`,
     * as the actual **`.ACT` collision-tree file loader** (version-
     * checked against literal `"0002"`) -- storing the resulting tree
     * handle into `DAT_8c148ce0`. This is the exact global this
     * session's earlier grenade-ballistics investigation already
     * treated as ground truth ("queries the level's `.ACT` collision
     * tree..., tree handle `DAT_8c148ce0`") without ever having found
     * where that handle gets loaded from. **This is that loader**:
     * the real ASB-facing "load a named `.ACT` collision file" call.
     * 66 real corpus call sites across 66 different scripts (1:1),
     * consistent with a one-time per-level collision-data load. See
     * API[221] below for the sibling loading into a 2nd, parallel
     * tree handle. Ground-truthed via FUN_8c024ea4/FUN_8c043124. This
     * port's own `.ACT` collision system (`src/act_loader.c`) loads
     * collision data through its own dedicated pipeline, not this ASB
     * path, so pop the 2 values to keep the stack balanced (previous
     * stub already did this correctly -- label-only fix).
     *
     * **Refined 2026-07-31 (todo.md entry 22)**: this is not "the
     * primary" tree of a primary/secondary pair -- see API[221] for
     * the three-layer picture. Its name argument is `"<Level>_dec"`
     * (52 of 66 sites; 52 matching `*_DEC.ACT` files exist on disk,
     * an exact match), and the other **14 sites pass an empty string
     * for both arguments**, i.e. deliberately load nothing.
     *
     * Those 14 are exactly `LICENCE_{A,AA,B,C}01`, `S{14,21,26,31,36,
     * 47,52}_FA` and `S{36,47,52}_BA` -- **every one a mode-6 level**
     * (the motorbike mode, API[224]), and specifically the pure riding
     * levels; the 7 mode-6 levels that DO load a `_dec` layer are the
     * `*_AP_OUT` ones. So the `_dec` layer is absent precisely where
     * the player never leaves the bike.
     *
     * That correlation is exact but it is **only a correlation** --
     * "_dec is the on-foot/walkable collision layer" is a hypothesis,
     * not a result, and is deliberately not asserted here. Against it:
     * `DAT_8c148ce0` has 31 readers, more than `_col`'s 17, which is
     * a lot for a supplementary layer. Naming it needs a consumer
     * traced, not another correlation.
     *
     * IMPLEMENTED 2026-08-19 (todo.md (259)).  Loading the layer does not
     * depend on naming it: `act_resolve_and_load()` already backs API[218]
     * and API[221], and the `_dec` files sit in the same `COLLISIONS/`
     * folder.  The open question above stands unchanged -- this fills the
     * tree, it does not claim to know what the tree means.
     *
     * The 14 empty-string call sites are handled explicitly rather than
     * left to the resolver: they are a deliberate "load nothing", so
     * reporting them as a miss would turn correct script behaviour into
     * 14 spurious errors per run. */
    const char *arg2 = asb_pop_str(s);
    const char *arg1 = asb_pop_str(s);
    if (g_dec_collision_loaded) {
        act_free(&g_dec_collision_tree);
        g_dec_collision_loaded = 0;
    }
    if ((!arg1 || !*arg1) && (!arg2 || !*arg2)) return;   /* the mode-6 riding levels */
    if (act_resolve_and_load(arg1, arg2, "COLLISIONS", &g_dec_collision_tree)) {
        g_dec_collision_loaded = 1;
        fprintf(stderr, "[asb] load_collision_tree_dec: loaded '%s%s' (%d nodes, %d polys, %d points)\n",
                arg1 ? arg1 : "", arg2 ? arg2 : "",
                g_dec_collision_tree.node_count, g_dec_collision_tree.poly_count,
                g_dec_collision_tree.point_count);
    } else {
        fprintf(stderr, "[asb] load_collision_tree_dec: '%s%s' not found under assets/<level>/COLLISIONS\n",
                arg1 ? arg1 : "", arg2 ? arg2 : "");
    }
}

static void api_221(asb_script_t *s)   /* [221] FUN_8c024f18  load_camera_collision -- was "load_collision_tree_secondary" */
{
    /* DC: identical to API[220] above (same FUN_8c043124 `.ACT`
     * collision-tree loader), but stores the result into
     * `DAT_8c148ce4`. 66 real corpus call sites across 66 different
     * scripts (1:1, matching API[220]'s own count, consistent with
     * both being called together per level). Ground-truthed via
     * FUN_8c024f18/FUN_8c043124; see API[220] above for the shared
     * loader writeup.
     *
     * **RESOLVED 2026-07-31 (todo.md entry 22)** -- this comment used
     * to say the purpose of the 2nd tree was "not individually
     * confirmed". It is the **camera-collision** mesh, on two
     * independent axes:
     *
     * 1. The name argument is `"<Level>_cam"` at **66 of 66** call
     *    sites, with no exceptions -- e.g. `E1_Angela_Indoor_cam`,
     *    `FactoryArea_cam`, `LEILA_OFF_cam`. On disk these are real
     *    files: 55 `*_CAM.ACT` under each level's `COLLISIONS/`
     *    folder, and they are substantial (`FACTORYAREA_CAM.ACT` is
     *    401 KB against `_COL.ACT`'s 600 KB), i.e. their own geometry
     *    rather than a marker.
     * 2. `DAT_8c148ce4`'s consumers are camera code -- FUN_8c0339e4
     *    and FUN_8c035c08, in the same 0x8c033xxx-0x8c035xxx range as
     *    the already-traced camera-slot machinery (FUN_8c0335a6 =
     *    API[132]'s parameter setter, FUN_8c03550c = the mode setter).
     *
     * So the three sibling loaders are not "resource / primary tree /
     * secondary tree" but three distinct-purpose collision layers,
     * each into its own global:
     *
     *   API[218] "<Level>_col" -> DAT_8c148cb8   world collision
     *   API[220] "<Level>_dec" -> DAT_8c148ce0   see API[220]
     *   API[221] "<Level>_cam" -> DAT_8c148ce4   camera collision
     *
     * IMPLEMENTED 2026-08-19 (todo.md (258)). The "same port-side note
     * as API[220] applies" this used to end on is stale:
     * `src/act_loader.c` and `act_resolve_and_load()` already exist and
     * already back API[218] and API[226], so the camera layer only ever
     * needed its own tree to load into.  The `_cam` files sit in the
     * same `COLLISIONS/` folder as `_col`, so the resolver call is
     * unchanged.
     *
     * Nothing queries this tree yet -- this port's camera does not do
     * collision.  Loading it is still worth doing: it is the third of
     * the three layers every level script loads together, and a parse
     * failure here is a real signal about the level's asset set. */
    const char *arg2 = asb_pop_str(s);
    const char *arg1 = asb_pop_str(s);
    if (g_camera_collision_loaded) {
        act_free(&g_camera_collision_tree);
        g_camera_collision_loaded = 0;
    }
    if (act_resolve_and_load(arg1, arg2, "COLLISIONS", &g_camera_collision_tree)) {
        g_camera_collision_loaded = 1;
        fprintf(stderr, "[asb] load_camera_collision: loaded '%s%s' (%d nodes, %d polys, %d points)\n",
                arg1 ? arg1 : "", arg2 ? arg2 : "",
                g_camera_collision_tree.node_count, g_camera_collision_tree.poly_count,
                g_camera_collision_tree.point_count);
    } else {
        fprintf(stderr, "[asb] load_camera_collision: '%s%s' not found under assets/<level>/COLLISIONS\n",
                arg1 ? arg1 : "", arg2 ? arg2 : "");
    }
}

static void api_222(asb_script_t *s)   /* [222] FUN_8c024fe8  set_input_context (tentative) */
{
    /* DC: pops 1 int (mode) and calls **`FUN_8c08e704(mode)`** alone
     * -- now traced (was "untraced" in an earlier pass): this is the
     * lower-level half of the mode-switch pair `API[224]`/
     * `set_game_mode` above calls together with `FUN_8c073870`.
     * `FUN_8c073870` itself already forwards into `FUN_8c08e704`
     * internally as its last step (confirmed reading its own body:
     * updates bookkeeping fields `DAT_8c151478`/`DAT_8c14b498`-`494`
     * from a per-mode virtual-control table, sets `DAT_8c14b61c`, then
     * calls `FUN_8c08e704`), so this API is a "raw" input-context
     * switch that skips that higher-level bookkeeping -- plausibly for
     * cases that only need the virtual-key/control-set change without
     * a full mode transition. Ground-truthed via FUN_8c024fe8/
     * FUN_8c08e704. No such input-context system exists on this port,
     * so pop the value to keep the stack balanced (previous stub
     * popped nothing — same bug class as API[397] etc.). */
    asb_pop_int(s);
}

/* The global game-mode register, DC DAT_8c14b61c. See game_mode.h for the
 * mode space and for the mode-13 deferral that is deliberately not modelled. */
static int g_game_mode = 0;
/* API[436] saves the pre-game-over mode here, mirroring DC `_DAT_8c238748`.
 * Nothing restores it yet -- the DC's restore path is part of the continue/
 * retry flow this port does not have. */
static int g_game_over_saved_mode = 0;
void game_mode_set(int mode) { g_game_mode = mode; }
int  game_mode_get(void)     { return g_game_mode; }

static void api_223(asb_script_t *s)   /* [223] FUN_8c024f8c  get_current_game_mode */
{
    /* DC: takes no VM operand — forwards the calling script's own
     * pointer into FUN_8c073980(), then pushes DAT_8c14b61c, the mode
     * index set by FUN_8c073904(mode) (which also loads a per-mode
     * 3-float config triple). Ground-truthed via FUN_8c024f8c (todo.md's
     * "Block 1 tail cleanup" find). This port has no game-mode tracker
     * distinct from g_asb_game_state (the scene flag read/written by
     * API[142]/[143], a different DC global) and FUN_8c073904's setter
     * isn't wired to any implemented API here, so push a 0 "default
     * mode" sentinel instead of leaving the stack unbalanced (previous
     * stub pushed nothing — same bug class as API[397] etc.).
     *
     * 2026-07-29: the comparison above is stale. `g_asb_game_state` is not a
     * scene flag written by API[142]/[143] -- those are the active-camera-slot
     * accessors (see api_143) and no longer touch it. FUN_8c073980's mode
     * remains unmodeled here either way.
     *
     * 2026-08-06: NOW MODELLED. API[224] stores into g_game_mode and this
     * pushes it back, so the set/get round-trip a script performs actually
     * works -- it used to set mode 5 and read back a hardcoded 0. */
    asb_push_int(s, game_mode_get());
}

static void api_224(asb_script_t *s)   /* [224] FUN_8c024fb4  set_game_mode */
{
    /* DC: pops 1 int (mode) and calls **`FUN_8c073870(mode)`** +
     * **`FUN_8c08e704(mode)`** -- the exact generic mode-switch pair
     * this entire session's investigation has cited by address dozens
     * of times (pause menu = mode `2`, gadget wheel/melee/spawn-reset
     * "reduced control" = mode `5`, mall-boss/dialog/message-box =
     * various others) without ever having found its own direct ASB
     * script entry point -- every prior finding assumed native C code
     * was the only caller. **This is that entry point**: scripts can
     * directly switch the game's global mode. 76 real corpus call
     * sites across 75 different scripts. Ground-truthed via
     * FUN_8c024fb4/FUN_8c073870/FUN_8c08e704. No such generic mode-
     * switch system exists on this port, so pop the value to keep the
     * stack balanced (previous stub popped nothing — same bug class
     * as API[397] etc.).
     *
     * **Added 2026-07-31 (todo.md entry 19)**: the mode values scripts
     * actually pass, across the whole corpus, with the two commonest
     * now identified from the game's own data (see API[242]):
     *
     *   mode 5  46 sites / 45 scripts  ON FOOT   LICENCE_x02/03/04,
     *           S27_HQ_*, S05_LAB, S37_39_MALL_*, ANGELA_F1, ...
     *   mode 6  21 sites / 21 scripts  MOTORBIKE LICENCE_x01 (the riding
     *           test), S{14,21,26,31,36,47,52}_AP_OUT, *_FA, *_BA
     *   mode 0   6 sites               cutscene  *_MOVIE, HEADHUNTER,
     *                                            HIGHPOLY
     *   mode 1   MAINMENU   mode 3  VRMENU   mode 24  5060HZ
     *
     * Caveat: the "pause menu = 2 / gadget wheel = 5" readings quoted
     * above come from earlier findings and were NOT re-verified to key
     * on this same global (DAT_8c14b61c). If they do, they are
     * compatible (gadgets are an on-foot activity), but that is a guess.
     * The whole-ROM comparison set against FUN_8c073980() is roughly
     * 0..0x1d, so this is one wide mode space, not a small enum.
     *
     * **2026-08-06 (todo.md (99))**: the value is now actually stored, so
     * API[223] can read it back. Also: the comparison set is 0..**0x1e**,
     * and the script-visible half above is only a third of the space.
     * Sweeping all 72 callers of FUN_8c073870 yields 35 sites with a
     * resolvable constant, including modes 2/4/8..13/15..19/21..23/26..30
     * that no script ever passes -- they are set from engine C code. Four
     * of them (10, 15, 21, 23) are the modes the radar suppresses on, and
     * all four turn out to be the same construct: a wrapper that saves the
     * current mode, sets a transient one, calls FUN_8c04efe0 -- the main
     * frame loop -- and restores. They are nested-modal-loop states, not
     * places the player "is". Mode 10 is the blocking modal message box
     * (API[351]/[352]/[524] all route through FUN_8c0a8600). */
    game_mode_set(asb_pop_int(s));
}

static void api_225(asb_script_t *s)   /* [225] FUN_8c02500c  load_room_gamedata */
{
    /* DC: pops 2 refs (name1, name2) and forwards to **FUN_8c0c0d4c**
     * -- the confirmed `.AGD` GameData **container dispatcher**
     * (`docs/formats.md`'s "AGD" section, already extensively ground-
     * truthed: `PATH`/`DOOR`/`ITEM`/`LOAT`/`DYNO`/`CAMS` sub-tags).
     * Builds the real path `HeadHunter\GameData\<name1><name2>.agd`
     * and dispatches each of the file's tags to its own confirmed
     * sub-parser, then runs 3 post-parse spawn loops that turn the
     * parsed placement data into **live spawned objects** via the
     * confirmed generic object-spawn primitive (`FUN_8c09934a`): (1)
     * a `0x2c`-byte-stride table (`DAT_8c14b0a0`/`_DAT_8c233ea8`) --
     * matches the doc's own noted `DOOR` in-memory stride exactly --
     * resolves each door's `Doors\<name>` model and spawns it; (2) the
     * confirmed `ITEM` runtime table (`DAT_8c150dec`/`DAT_8c150df0`,
     * `0xc`-byte stride) resolves `Items\<name>` and spawns each
     * pickup; (3) a 3rd `0xc`-byte-stride table (`DAT_8c14b0ac`/
     * `_DAT_8c23556c`) resolves object names directly (no `Doors\`/
     * `Items\` prefix) and spawns them too -- plausibly the actual
     * `DYNO` (generic prop/interactive-scenery) instantiation the doc
     * previously only connected to a name-keyed *lookup*, not a spawn
     * call. **This closes docs/formats.md's own explicitly-flagged
     * gap**: "not yet wired into gameplay: no ASB API integration...
     * exists yet (e.g. an `assign_patrol_path`-shaped entry point)" --
     * `API[225]` is exactly that entry point, the real "load this
     * room's GameData and populate it" call triggered once per level/
     * room. 62 real corpus call sites across 62 different scripts
     * (1:1, consistent with one call per room). Ground-truthed via
     * FUN_8c02500c/FUN_8c0c0d4c (cross-referenced against the already-
     * extensive AGD documentation). This port has its own standalone,
     * tested `.AGD` parser (`src/agd_loader.c`) but no object-spawning
     * consumer wired to it yet -- this is the concrete native-code
     * reference for building that consumer. Pop shape was already
     * correct (label-only fix).
     *
     * 2026-07-31: the DYNO third of that spawn work is now implemented, and
     * this is the call that runs it -- see agd_dyno_spawn_all(). That is what
     * makes `API[28]`/get_object_by_gamedata_id resolve: its argument is a
     * DYNO id, and until there was a spawned object behind each id there was
     * nothing for it to return. 610 DYNO instances exist across the 54 shipped
     * .AGD files (max 51 in one room), naming models like "Mall\DSO_Stain01"
     * that resolve to real archive entries (OBJECT\MALL\DSO_STAIN01.AOB).
     *
     * The DOOR and ITEM loops are still not implemented -- doors need the
     * `Doors\` prefix and a door-state machine, items the license/progress
     * gate noted in agd_loader.h's AgdItemInstance.
     *
     * The two popped strings are the room name halves the DC concatenates
     * into `HeadHunter\GameData\<a><b>.agd`. As with API[57]/load_backdrop,
     * reconstructing that path byte-for-byte is unnecessary here: the archive
     * currently mounted holds exactly one .AGD, so it is found by extension.
     * That equivalence holds for all 54 archives, checked, not assumed. */
    asb_pop_ref(s);
    asb_pop_ref(s);

    int ec = game_ahf_entry_count();
    for (int i = 0; i < ec; i++) {
        const char *p = game_ahf_entry_path(i);
        if (!p) continue;
        size_t len = strlen(p);
        if (len < 5 || strcasecmp(p + len - 4, ".AGD") != 0) continue;
        if (!game_ahf_find_entry(p)) continue;

        int size = game_ahf_entry_size();
        const uint8_t *data = (const uint8_t *)game_ahf_entry_data();
        AgdFile agd;
        if (data && size > 0 && agd_load(&agd, data, (size_t)size)) {
            /* FUN_8c0c0d4c's three spawn loops, in the DC's own order: DOOR,
             * then ITEM, then DYNO. Doors and items were parsed and dropped on
             * the floor until 2026-08-20 -- see agd_loader.h's DOOR/ITEM block
             * for the record layouts and API[320]/[344]/[345] for what the two
             * tables are looked up by. */
            agd_door_spawn_all(&agd);
            agd_item_spawn_all(&agd);
            agd_dyno_spawn_all(&agd);
            agd_free(&agd);
        }
        break;
    }
}

static void api_226(asb_script_t *s)   /* [226] FUN_8c02503c  load_act_resource(arg1, arg2) */
{
    /* LIFO pop: 2nd call-site arg comes off the stack first. FUN_8c02503c
     * builds the path in call order (prefix + arg1 + arg2 + suffix), so
     * arg1 is popped second here. */
    const char *arg2 = asb_pop_str(s);
    const char *arg1 = asb_pop_str(s);


    if (g_ambience_zone_loaded) {
        act_free(&g_ambience_zone_tree);
        g_ambience_zone_loaded = 0;
    }

    if (act_resolve_and_load(arg1, arg2, "TRIGGERS", &g_ambience_zone_tree)) {
        g_ambience_zone_loaded = 1;
        fprintf(stderr, "[asb] load_act_resource: loaded '%s%s' (%d nodes, %d polys, %d points)\n",
                arg1 ? arg1 : "", arg2 ? arg2 : "",
                g_ambience_zone_tree.node_count, g_ambience_zone_tree.poly_count,
                g_ambience_zone_tree.point_count);
    } else {
        fprintf(stderr, "[asb] load_act_resource: '%s%s' not found under assets/<level>/\n",
                arg1 ? arg1 : "", arg2 ? arg2 : "");
    }
}

static void api_227(asb_script_t *s)   /* [227] FUN_8c0250b0  set_flag_8c148d2c(is_zero) (tentative, low confidence) */
{
    /* DC: pops 1 int, forwards to FUN_8c042f5c, now fully traced: sets
     * `DAT_8c148d2c = (param == 0)` — a simple boolean-inverted flag
     * store, no other side effects. The flag's own consumer(s) weren't
     * traced this pass, so its actual meaning is unconfirmed. All 6
     * real corpus call sites are in a single script, `S22_GS_AS.ASB`
     * (Gas Station level). Ground-truthed via FUN_8c0250b0/FUN_8c042f5c.
     * No such flag exists on this port, so pop the value (previous stub
     * already did this correctly — label-only fix). */
    asb_pop_int(s);
}

static void api_228(asb_script_t *s)   /* [228] FUN_8c0250ce  get_last_zone_transition -- was mislabeled "get_frame_count" */
{
    /* CORRECTED 2026-07-29. "get_frame_count" was never ground-truthed and
     * is wrong. FUN_8c0250ce is a one-line read of DAT_8c14a160, and that
     * global has exactly one writer in the whole ROM: FUN_8c04ec14, the
     * ambience-zone dispatcher this file already ports faithfully (see
     * asb_ambience_zone_dispatch_events). There it is assigned the value
     * that is simultaneously broadcast as the event 9/10 argument -- a zone
     * id, not a frame number.
     *
     * The write sits *inside* the `previous != 0 && new != previous` branch,
     * i.e. under precisely the condition that fires the zone-*leave* event,
     * so it holds the target of the last zone-to-zone transition and is
     * deliberately NOT updated when a zone is entered from zone 0. The port
     * mirrors that condition exactly rather than returning the live zone,
     * which would be the easier and slightly wrong answer.
     *
     * 16 corpus call sites, 11 of them feeding a branch directly. */
    asb_push_int(s, g_asb_zone_transition);
}

/* The pending level change: DC `_DAT_8c2476ac` (the destination-name buffer)
 * plus its flag, and the entry transform API[234] stages alongside it.
 *
 * The DC deliberately does not switch levels inside the script call -- it
 * stages the destination and raises a flag, and something outside the script
 * pass acts on it later (FUN_8c04d58c is one of the places that reads the
 * buffer back).  Tearing the level down mid-dispatch would pull the running
 * scripts out from under themselves.
 *
 * This port stages identically.  The applying half is deliberately NOT here:
 * the level teardown/rebuild lives in game_main.c's scene code, so that is
 * where asb_take_pending_level() belongs -- see asb_level.h. */
static char  g_pending_level[64] = {0};
static int   g_pending_level_set = 0;
static float g_next_spawn_pos[3] = {0, 0, 0};
static float g_next_spawn_yaw    = 0.0f;
static int   g_next_spawn_camera = -1;
static int   g_next_spawn_set    = 0;

int asb_take_pending_level(char *name_out, size_t name_cap,
                           float pos[3], float *yaw, int *camera_slot)
{
    if (!g_pending_level_set) return 0;
    if (name_out && name_cap) snprintf(name_out, name_cap, "%s", g_pending_level);
    int have_spawn = g_next_spawn_set;
    if (have_spawn) {
        if (pos) { pos[0] = g_next_spawn_pos[0]; pos[1] = g_next_spawn_pos[1]; pos[2] = g_next_spawn_pos[2]; }
        if (yaw) *yaw = g_next_spawn_yaw;
        if (camera_slot) *camera_slot = g_next_spawn_camera;
    }
    g_pending_level_set = 0;
    g_next_spawn_set    = 0;
    return have_spawn ? 2 : 1;
}

static void api_229(asb_script_t *s)   /* [229] FUN_8c025f66  request_level_change(name) -- sets the pending destination; "menu name" was too narrow */
{
    /* NOT an object reference op -- ground-truthed via FUN_8c025f66, which
     * pops a ref and forwards it straight into FUN_8c095444. That target
     * was already independently ground-truthed for API[232]'s comment
     * (search "ContinueMenu" in this file): it strcmp()s the popped string
     * against the current UI-context name buffer and against the literal
     * "ContinueMenu", strcpy()s it in on a mismatch, clears a 64-byte
     * buffer, and sets a "menu transition pending" flag (DAT_8c150e64)
     * that FUN_8c0954b4 later consumes to actually apply the change.
     * API[229] only does this "request" half (API[232]/FUN_8c025fdc pops
     * an extra int and also calls FUN_8c0954b4 immediately after, i.e.
     * request-and-apply in one call). No menu system exists on this port,
     * so the popped name is discarded -- pop shape (1 ref, no push) was
     * already correct.
     *
     * **BROADENED 2026-07-31 (todo.md entry 23): this is the game's
     * LEVEL-CHANGE request, not just a menu one.** The mechanism above
     * is right; the scope was too small. `tools/api_string_args.py`
     * shows **all 164 resolved arguments are level/scene names** --
     * `S37_39_MALL_SHOP` (8), `LEILA_Office` (7), `S37_39_MALL_GAR` (7),
     * `S52_FA` (7), `S21_FA` (5), ... -- across 64 scripts. `MainMenu`
     * and `ContinueMenu` are just two more names the same buffer can
     * hold, which is why they show up as literals in FUN_8c095444.
     *
     * Reading FUN_8c0954b4 (the consumer of the DAT_8c150e64 flag) to
     * the end confirms it: on a pending request it runs a ~10-call
     * teardown sequence (FUN_8c0d7918/FUN_8c071c98/FUN_8c08ec7a/
     * FUN_8c09fe1a/FUN_8c0d5bde/FUN_8c02b920/FUN_8c0d7118/FUN_8c0ea6fc/
     * FUN_8c054214/FUN_8c030c0e), special-cases the two menu names, then
     * builds **`"AHFDATA\%s%s"` + `".AHF"`** from the name buffer and
     * loads that archive via FUN_8c019148 -- the exact
     * `AHFDATA\<Level>.AHF` layout this port's own ahf_manager.c
     * searches -- and finally dispatches **ASB event 0xe** with the name
     * (`FUN_8c0dc278(script, 0xe, 0x8c2476ac, 0)`). So event 0xe is the
     * level-change event, and 0x8c2476ac is the pending-level-name
     * buffer (also compared against the level name "S69_DN" in
     * FUN_8c04d58c, further confirming what it holds).
     *
     * Label kept descriptive of what the call does rather than renamed
     * outright: it sets the pending destination and raises the flag;
     * API[232] is the request-and-apply variant.
     *
     * IMPLEMENTED 2026-08-19 (todo.md (261)) -- the staging half, which is
     * all this API does on the DC either. */
    const char *name = asb_pop_str(s);
    if (!name || !*name) return;
    snprintf(g_pending_level, sizeof(g_pending_level), "%s", name);
    g_pending_level_set = 1;
    fprintf(stderr, "[asb] request_level_change: '%s' staged\n", g_pending_level);
}

static void api_230(asb_script_t *s)   /* [230] FUN_8c025f94  transition_to_menu */
{
    /* Completing a trace left "untraced": FUN_8c095274 is a menu-
     * transition cleanup/setup routine, branching on the current menu
     * mode (via the same FUN_8c073980 mode-read helper used by
     * cutscene_op/API[438]): mode 5 tears down an active-game-session
     * context, mode 6 does an alternate cleanup path; both then fall
     * through a shared tail that resets several subsystems and
     * unconditionally loads "AHFDATA_HighPoly.ahf" (likely menu
     * character-portrait/background assets) plus a handful of other
     * calls. Address-adjacent to the already-documented ContinueMenu/
     * MAINMENU cluster (API[229]/[232]/[233]). Exact DC name not
     * confirmed, "transition_to_menu" is a functional description, not
     * asserted verbatim. Ground-truthed via FUN_8c025f94/FUN_8c095274.
     * Takes no VM operand, forwards the calling script's own pointer.
     * No menu system exists on this port, so this stays a no-op
     * (already had the correct empty shape). */
    (void)s;
}

/* ------------------------------------------------------------------ */
/* The level's shared item-interaction script (API[231])                */
/* ------------------------------------------------------------------ */

/* The DC keeps the registering script's own context pointer in
 * DAT_8c151dec -- one per level, set from inside the script that wants
 * the job (75 corpus call sites, 75 different scripts, exactly one
 * each). */
static asb_script_t *s_item_script;

void asb_set_item_interaction_script(asb_script_t *sc)
{
    s_item_script = sc;
    if (sc)
        fprintf(stderr, "[item] interaction script registered: '%s'\n",
                sc->name ? sc->name : "?");
}

asb_script_t *asb_item_interaction_script(void) { return s_item_script; }

void asb_item_interaction_reset(void) { s_item_script = NULL; }

static void api_231(asb_script_t *s)   /* [231] FUN_8c025fac  register_item_interaction_script (tentative) */
{
    /* DC: pops 1 int (unused -- passed through to itself via a
     * decompiler register artifact) and calls **`FUN_8c094e6c`** --
     * the confirmed full level-load reset function ([[project_load_
     * script_discovery]]'s "-2 current-script slot" investigation:
     * "called once per level load with a fixed global name buffer") --
     * then sets **`DAT_8c151dec`** to the calling script's own context
     * pointer. `DAT_8c151dec` is the exact global this project's item-
     * pickup investigation already ground-truthed as "a fixed script
     * ref... every item pickup in a level gets the same generic
     * interaction script attached automatically" (`todo.md`'s "Item
     * pickups are script-driven" Follow-up 6). Reads as "register the
     * calling script as the level's shared item-interaction handler,
     * as part of a full level-load reset" -- a plausible per-level
     * init call (self-registering the item-pickup logic once). 75 real
     * corpus call sites across 75 different scripts (1:1), consistent
     * with a one-time per-level init call. Ground-truthed via
     * FUN_8c025fac/FUN_8c094e6c. No such item-interaction system
     * exists on this port, so pop the value to keep the stack balanced
     * (previous stub popped nothing — same bug class as API[397]
     * etc.).
     *
     * IMPLEMENTED 2026-08-20 (todo.md (278)): the registration half only,
     * and that is the whole of what this API does -- `DAT_8c151dec` now has
     * an equivalent here (asb_item_interaction_script(), asb_level.h).  The
     * DC's other action, calling the full level-load reset FUN_8c094e6c, is
     * already this port's own level teardown and is not re-run from inside a
     * script pass.
     *
     * What is still missing is the CONSUMER, and it is missing because it
     * has never been found: the touch trigger that fires this script when
     * the player walks into a placed AGD ITEM record is still unlocated (see
     * memory project_item_pickup_system).  Inventing a proximity test here
     * would be inventing the mechanism, not porting it. */
    asb_pop_int(s);
    asb_set_item_interaction_script(s);
}

static void api_232(asb_script_t *s)   /* [232] FUN_8c025fdc  reinit_continue_menu(name, mode) (tentative) */
{
    /* DC: pops 1 ref + 1 int, forwards them to FUN_8c095444
     * ("ContinueMenu" — compares the current UI-context name before
     * re-initializing) then calls FUN_8c0954b4(), no return value.
     * Ground-truthed via FUN_8c025fdc. No menu system exists on this
     * port, so pop the 2 values to keep the stack balanced (previous
     * stub popped nothing — same bug class as API[397] etc.). */
    asb_pop_ref(s);
    asb_pop_int(s);
}

static void api_233(asb_script_t *s)   /* [233] FUN_8c026018  scroll_mainmenu_items(from_index, to_index) (tentative) */
{
    /* DC: pops 2 ints, forwards them to FUN_8c04f74c ("MAINMENU" — a
     * scrolling/highlight-position interpolation loop over up to 108
     * entries), no return value. Ground-truthed via FUN_8c026018. Pop
     * the 2 values (previous stub popped nothing — same bug class as
     * API[397] etc.). */
    asb_pop_int(s);
    asb_pop_int(s);
}

static void api_234(asb_script_t *s)   /* [234] FUN_8c026048  set_next_level_spawn(camera_slot, x, y, z, yaw_deg) */
{
    /* CORRECTED 2026-08-11. This was `focus_mainmenu_item_by_position
     * (tentative)`, inherited from API[235]'s by-name MAINMENU lookup because
     * both funnel through the same staging setter FUN_8c0957b4. The staging
     * setter is generic; its *consumer* is not, and the consumer is what
     * names this call.
     *
     * Register mapping read out of the instruction stream, not from Ghidra's
     * parameter numbering (which misorders SH-4 mixed int/float arguments) --
     * FUN_8c0957b4 stores r4 -> 0x8c248364, fr4..fr7 -> 0x8c248368/6c/70/74,
     * then sets the pending flag DAT_8c248360 = 1. FUN_8c026048 multiplies
     * the first-popped float by the literal at 0x8c0260ac, which reads out of
     * the ROM as 0.017453292 = pi/180, so that argument is an angle in
     * DEGREES. The corpus agrees at every one of its 313 fully-constant call
     * sites: the last argument is a whole number inside [-360, 360].
     *
     * Consumer: FUN_8c09568c, called from FUN_8c0954b4 right after a level's
     * AHF load fires event 0x0e, and gated on exactly that pending flag:
     *     if (DAT_8c248360 != '\0') FUN_8c09568c();
     * It branches on the game mode (FUN_8c073980): mode 5 (on foot) copies
     * the staged Vec3 into the player context via
     * FUN_8c0ff994(0x8c2e1a14, &DAT_8c248368) and the angle into
     * _DAT_8c2e1a9c/_DAT_8c2e1aa0; mode 6 (motorbike) puts it on the bike
     * object instead (FUN_8c011130(_DAT_8c2e1570 + 8, ...)). It then clears
     * the flag and calls FUN_8c037520(_DAT_8c248364) -- the confirmed active-
     * camera-slot setter behind API[142]/[143]/[144], which indexes
     * &DAT_8c2051d0 + slot*4 and prints "%d No such camera!" on a miss. So
     * the int is a CAMERA SLOT, not a menu index.
     *
     * In other words this is the first half of the level-transition idiom:
     *     API[5] fade -> API[426] sleep -> API[234] stage -> API[229] change
     * 197 of the 313 sites are immediately followed by API[229]. Three other
     * call sites of FUN_8c09568c apply the same staged transform right before
     * firing event 0x01 at the level's director script, and one more sits in
     * the post-death continue path, so this is also where the player's start
     * position and respawn point come from.
     *
     * The port has no level-to-level transition, so the staged values have
     * nowhere to be applied yet; pop the (already correct) shape. What this
     * finding is really worth is the corpus table it makes readable -- 82
     * destination levels with real entry transforms, see todo.md (169).
     *
     * IMPLEMENTED 2026-08-19 (todo.md (261)).  "The staged values have
     * nowhere to be applied yet" is now half wrong: there is still no
     * transition, but the values do have somewhere to live.  API[229]
     * stages the destination, this stages the entry transform that goes
     * with it, and asb_take_pending_level() hands both over together. */
    float yaw = asb_pop_float(s);
    float z   = asb_pop_float(s);
    float y   = asb_pop_float(s);
    float x   = asb_pop_float(s);
    int   cam = asb_pop_int(s);
    g_next_spawn_pos[0] = x;
    g_next_spawn_pos[1] = y;
    g_next_spawn_pos[2] = z;
    g_next_spawn_yaw    = yaw;
    g_next_spawn_camera = cam;
    g_next_spawn_set    = 1;
}

static void api_235(asb_script_t *s)   /* [235] focus_mainmenu_item_by_name(name_ref) — FUN_8c0260b4 -> FUN_8c04f82c */
{
    /* DC: pops 1 ref (item name), forwards it to FUN_8c04f82c, which
     * linearly scans the same up-to-108-entry `"MAINMENU"` table
     * documented for API[233]'s target (0x18-byte stride, name string at
     * each entry) via a confirmed string-compare helper
     * (`FUN_8c0dd3a4`), and on a match: computes a scaled position value
     * from the matched entry's fields and calls **`FUN_8c0957b4`** — the
     * exact same function API[234] above calls directly with explicit
     * popped floats — then calls the confirmed **`FUN_8c095444`**
     * ("ContinueMenu" UI-context setter, already ground-truthed) with the
     * matched item's own name, switching UI focus to it. On no match,
     * builds and hard-errors a "no such entry" message. Reads as
     * **"find a named MAINMENU item and give it UI focus"** — the by-name
     * counterpart to API[234]'s by-index item setter. (This particular
     * wrapper passes the same popped ref for what the callee's decompiled
     * signature treats as 3 separate parameters — likely decompiler
     * register-aliasing noise around an unused position argument in this
     * specific call path, not a real 3-argument call; only the name
     * lookup is confidently modeled here.) No return value.
     * Ground-truthed via FUN_8c0260b4 -> FUN_8c04f82c -> FUN_8c0957b4/
     * FUN_8c095444. No MAINMENU system exists on this port, so this stays
     * a no-op. Pop the ref (previous stub popped nothing — same bug
     * class as API[397] etc.). */
    asb_pop_ref(s);
}

static void api_236(asb_script_t *s)   /* [236] FUN_8c0260d2  script_notify */
{
    /* DC: pops 1 ref and forwards it verbatim to FUN_8c095814 (whose
     * own decompiled signature shows 0 params -- a register-passed-arg
     * signature mismatch, same recurring decompiler artifact class as
     * FUN_8c07afd0 elsewhere in this file). FUN_8c095814 re-asserts the
     * "staged/pending" flag API[234] above's FUN_8c0957b4 also sets
     * (DAT_8c248360 = 1) and forwards the LAST of that call's 5 staged
     * globals (0x8c248378) into FUN_8c095444, the confirmed
     * "ContinueMenu" UI-context/focus function (see API[232]/[234]/
     * [235] above). **0 real corpus call sites** -- this API is present
     * in the table and has a real, traceable DC implementation, but no
     * shipped script ever calls it, so the exact intended relationship
     * to API[234]'s staged record couldn't be observed end-to-end.
     * Ground-truthed via FUN_8c0260d2/FUN_8c095814/FUN_8c095444. No
     * MAINMENU/focus system exists on this port, so pop the 1 ref to
     * keep the stack balanced (previous stub popped nothing at all --
     * same bug class as API[397] etc., latent/harmless in practice
     * since no real script exercises it, but fixed for correctness). */
    asb_pop_ref(s);
}

static void api_237(asb_script_t *s)   /* [237] FUN_8c0260f4  show_localized_dialogue_line */
{
    /* DC: pops a ref (a symbolic dialogue-line key), looks it up in the
     * current level's per-level locale CSV hash table (&DAT_8c14b658,
     * built by FUN_8c07b0a0/FUN_8c07ae5a from "Locale\<level>.csv" --
     * see todo.md's "Localization / subtitles" row for the full format
     * writeup) via FUN_8c07afd0, falls back to the raw key string
     * itself if not found, formats the result into a fixed global text
     * buffer, and stores that buffer's pointer into _DAT_8c2461c0. A
     * separate per-frame renderer (FUN_8c08e9b2, gated on the
     * subtitle-display-enabled flag API[559] below sets) draws whatever
     * is currently staged there via Font_EstileSmall at a fixed screen
     * position -- i.e. this is the real "display this dialogue line as
     * an on-screen subtitle" call. 66 real corpus call sites across 66
     * different scripts (near-1:1 with the 71 real per-level locale
     * CSVs found this session), confirming this is a central, heavily-
     * used API, not an edge case. No subtitle-rendering system exists
     * on this port, so pop the ref to keep the stack balanced (previous
     * stub popped nothing -- same bug class as API[397] etc.).
     * Ground-truthed via FUN_8c0260f4/FUN_8c07afd0/FUN_8c08e9b2. */
    /* 2026-07-25: IMPLEMENTED. The per-level locale table is loaded by
     * `locale_load_from_ahf()` and `ui_text` owns the staged line plus the
     * per-frame draw, matching the DC's split between this "stage a line"
     * call and the separate renderer FUN_8c08e9b2 gated on API[559]'s flag.
     * An unknown key renders as the key itself, exactly as on the DC --
     * note that looks correct in English, because a locale record's first
     * field is both its key and its English text. */
    const char *key = asb_pop_str(s);
    asb_ensure_ui_text();
    ui_text_set_subtitle(key);
}

static void api_238(asb_script_t *s)   /* [238] FUN_8c0250f8  load_lightmap */
{
    /* DC: pops a name ref, forwards to FUN_8c095930 -- a real, previously
     * unlabeled resource loader: resolves "LightMaps\<name>" via the
     * confirmed by-name texture-handle resolver (FUN_8c0c292c, the same
     * one this project's font-loading investigation already
     * ground-truthed), registers it into a fixed 32-slot table with a
     * type tag (0x54), and returns the new slot index (or 0 if the
     * table is full). 10 real corpus call sites, all in "DSO_" (Dynamic
     * Scripted Object) instance scripts for flammable/explosive props
     * -- DSO_BARREL, DSO_FUELPUMP, DSO_GAS_BIKE(2), DSO_CAR_EXPLOSION1
     * -- consistent with loading a temporary fire/explosion-glow
     * lightmap for these objects when triggered. No lightmap system
     * exists on this port, so push a null slot index. Ground-truthed
     * via FUN_8c0250f8/FUN_8c095930. */
    asb_pop_ref(s);
    asb_push_int(s, 0);
}

static void api_239(asb_script_t *s)   /* [239] FUN_8c02512c  register_glow(lightmap_slot, object, ...) -- was register_blast_zone, see below */
{
    /* DC: pops 5 floats + 3 ints, forwards to `FUN_8c0959bc` — a 10-
     * slot registration table (`&DAT_8c2483ac`, 0x2c-byte stride) whose
     * per-frame consumer (`FUN_8c095ba8`) computes the distance from a
     * reference point (a camera-like `param_3+0xc` position) to each
     * active slot's stored position, compares it against a radius-sum
     * threshold, and color-codes the result (green `0x8000ff00` vs.
     * white/gray `0x80ffffff`, gated by a `DAT_8c147b54` debug toggle)
     * — a real-time debug-visualized proximity/radius check, plausibly
     * an explosion blast-radius zone given all 10 real corpus call
     * sites are the same DSO_BARREL/DSO_CAR_EXPLOSION1 explosive-prop
     * scripts as `API[30]`/`API[504]`/`API[505]`. Exact per-argument
     * field meaning (which 3 of the 5 floats are xyz vs. radius/extra)
     * not independently disambiguated — flagged tentative. Ground-
     * truthed via FUN_8c02512c/FUN_8c0959bc/FUN_8c095ba8. No such zone-
     * registration system exists on this port, so pop the correct shape
     * (previous stub already did this correctly — label-only fix). 
     *
     * SHARPENED 2026-08-13 (todo.md (210)) -- it is a GLOW, not a damage
     * zone. All 16 corpus call sites push the identical literals
     * `900f, 0.00075f, 15, 255f, -23f, 1f`, and one of the other pushes
     * is the variable holding API[238]'s RETURN VALUE: DSO_BARREL calls
     * API[238] (load_lightmap) at instruction 28 and STOREs the slot
     * index to d2+200, then hands d2+200 to API[239] at instruction
     * 254. That index lands in the pool record's +0x02, which the
     * renderer FUN_8c095ba8 uses to index the very 32-slot lightmap
     * table API[238] fills (_DAT_8c247358[4] + idx*0x10). The per-frame
     * tick FUN_8c095b08 then runs 255 down by 23/frame (clamped at 0)
     * over the 15-frame lifetime -- an explosion glow that follows its
     * object, not a blast radius. Damage is API[206]. Which literal is
     * which field is a fit, not a proof: the SH-4 argument registers
     * were not mapped.
     */
    asb_pop_float(s);
    asb_pop_float(s);
    asb_pop_float(s);
    asb_pop_int(s);
    asb_pop_float(s);
    asb_pop_float(s);
    asb_pop_int(s);
    asb_pop_int(s);
}

static void api_240(asb_script_t *s)   /* [240] FUN_8c0251ac  register_marker_variant_b */
{
    /* CORRECTED 2026-08-13 (todo.md (209)): this is NOT a subtitle call.
     * The old label ("show_subtitle_variant_a", filed under the
     * API[246]/[249] text cluster via "the common 0x8c2e1a14 global and
     * FUN_8c10b000 text-render primitive") is contradicted by the code:
     * FUN_8c0251ac forwards to FUN_8c095a4c, which touches neither of
     * those and instead stores into 0x8c2483ac / +0x04 / +0x20 / +0x24 /
     * +0x28 -- byte-for-byte the same fields FUN_8c0959bc writes for
     * API[239] one handler above. API[240] is a second spawner into the
     * very same 10-slot pool, not a different subsystem.
     * That pool (0x8c2483ac, 0x2c stride, 10 slots): +0x00 active,
     * +0x02 type, +0x04 the tracked object, +0x08..+0x10 its position
     * re-copied every frame, +0x1c a value integrated by +0x24 which is
     * itself integrated by +0x28 and clamped at 0, +0x20/+0x22
     * duration/frame counter. Tick: FUN_8c095b08 (per frame via
     * FUN_8c0c3b20); draw: FUN_8c095ba8; reset: FUN_8c0958e4.
     * Stack shape unchanged -- 6 floats + 2 ints; label + comment only.
     * Still no such system on this port. */
    asb_pop_float(s); asb_pop_float(s); asb_pop_float(s);
    asb_pop_float(s); asb_pop_float(s); asb_pop_float(s);
    asb_pop_int(s); asb_pop_int(s);
}

static void api_241(asb_script_t *s)   /* [241] possess_as_player(handle) -- FUN_8c025f48 */
{
    /* DC: pops one object handle, resolves it (FUN_8c0dc150, the same
     * generic stack-pop primitive as API[57]'s FUN_8c0dc162), and calls
     * FUN_8c0caa44(handle, handle), which sets _DAT_8c2e1a38 = handle --
     * the literal "currently possessed player object" global this port's
     * own [[project_input_registry_correction]] investigation spent 9
     * Follow-ups looking for the writer of. Corpus-wide: 154 real call
     * sites, overwhelmingly right after API[14]/spawn_object -- i.e. the
     * real DC init sequence for entering on-foot play is "spawn Jack's
     * GameObject, then possess it," not a discrete "become the player"
     * state transition on an existing object. FUN_8c0caa44 also
     * conditionally calls a real (confirmed via manual SH4 prologue
     * decode: mov.l r8,@-r15 / sts.l pr,@-r15 / add #-24,r15 -- a normal
     * function entry, not data) but never-auto-analyzed function at
     * 0x8c100c7c when mode==5 -- not yet force-decompiled. See AGENTS.md's
     * "Player controller" section for the full writeup, including where
     * the per-object animation tick (FUN_8c0f1d84) branches on
     * `object == _DAT_8c2e1a38` for player-specific position logic.
     *
     * IMPLEMENTED (2026-07-25) -- the reconciliation the old note deferred.
     * The two halves that had to be squared:
     *
     *   - `level_spawn_jack()` (game_main.c) builds the *real* Jack:
     *     JACKHALFACTION.AOB, its 124 animation clips, the weapon-submesh
     *     hiding, and `asb_set_player_slot()`. It runs before
     *     `level_reload_scripts()`, so by the time a script executes, a
     *     fully-formed player already exists.
     *   - `API[14]/spawn_object` allocates a real but *model-less* slot and
     *     returns its index, which the script stores in a local and then
     *     hands to this call. Everything the script later does to "the
     *     player" goes through that handle.
     *
     * So the reconciliation is about handle *identity*, not placement:
     * swap the two slot pointers so the script's handle resolves to the
     * real Jack, retire the placeholder in the old player slot, and move
     * the player-slot marker across. Slot indices stay stable for every
     * other handle the script is holding -- deliberately NOT objman_free(),
     * which compacts mgr->slots[] and would shift every index above it.
     *
     * Explicitly NOT done: adopting the placeholder's position. Corpus
     * scan of all 154 spawn->possess pairs (every `CALL_API 14` with a
     * `CALL_API 241` within 10 instructions, across all 297 scripts):
     * **154 of 154 push (0,0,0)** as the spawn coordinates. Not one site
     * carries a start position, so taking it would teleport Jack to the
     * world origin and be strictly worse than the centroid estimate
     * level_spawn_jack() already makes. Where the DC gets the real start
     * position from is still open (an actionpoint/start marker is the
     * obvious candidate) -- see todo.md. */
    int handle = asb_pop_int(s);
    GameObject *target = asb_resolve_obj(handle);
    if (!target) return;

    int         pslot  = asb_get_player_slot();
    GameObject *player = asb_resolve_obj(pslot);
    if (target == player) return;   /* already possessed */

    if (player && player->aob_model && !target->aob_model) {
        ObjectManager *mgr = objman_get_global();
        mgr->slots[handle] = player;
        mgr->slots[pslot]  = target;
        target->flags &= ~(OBJ_FLAG_ACTIVE | OBJ_FLAG_VISIBLE);
        asb_set_player_slot(handle);
        fprintf(stderr, "[asb] possess_as_player: handle %d now IS '%s' "
                        "(placeholder retired into slot %d)\n",
                handle, player->name[0] ? player->name : "?", pslot);
    } else {
        asb_set_player_slot(handle);
        fprintf(stderr, "[asb] possess_as_player: handle %d ('%s')\n",
                handle, target->name[0] ? target->name : "?");
    }
}

/* API[242]'s two preload sets, transcribed from FUN_8c111f9c's two literal
 * blocks.  Order is the DC's own slot order: the index each name loads into is
 * its position here, because FUN_8c0bdaac's 2nd argument counts 0,1,2,... down
 * each block.  Spot-checked 8 of them against the shipped archive
 * (Straight -> HERO/OBJECT/JACK/STRAIGHT.AIA, and so on) -- all present. */
static const char *const k_animset_bike[] = {
    "Straight", "StraightTurnRight", "StraightTurnLeft",
    "StraightTurnRightLeanRight", "StraightTurnLeftLeanRight",
    "StraightTurnRightLeanLeft", "StraightTurnLeftLeanLeft",
    "StraightLeanRight", "StraightLeanLeft",
    "Forward", "ForwardTurnRight", "ForwardTurnLeft",
    "ForwardTurnRightLeanRight", "ForwardTurnLeftLeanRight",
    "ForwardTurnRightLeanLeft", "ForwardTurnLeftLeanLeft",
    "ForwardLeanRight", "ForwardLeanLeft",
    "BothFeetOnGround",
    /* DC slot 19 is DAT_8c140b6c, an unnamed string constant Ghidra recovered
     * no label for.  Left out rather than guessed at: that costs one of 20
     * bike clips and invents nothing. */
};
static const char *const k_animset_cover[] = {
    "HeadStraight", "Ready",
    "StandWallLeft", "StandWallLeftHW", "StandWallRight", "StandWallRightHW",
    "CrouchStandWallLeft", "CrouchStandWallLeftHW",
    "CrouchStandWallRight", "CrouchStandWallRightHW",
    "HitFront1_1", "HitFront1_2", "HitFront1_3",
    "HitFront2_1", "HitFront2_2", "HitFront2_3",
    "HitFront3_1", "HitFront3_2", "HitFront3_3",
    "HitBack1", "HitBack2", "HitBack3",
};

/* Which character the player controls: 0 = Jack, 1 = Angela.  DC
 * `_DAT_8c2e1a3c`, written by both API[242] and API[243]. */
static int g_asb_active_character = 0;
int asb_get_active_character(void) { return g_asb_active_character; }

/* Resolve `<dir><name>.aia` in the current archive and parse it, the same way
 * API[88] does.  Returns 1 if the clip really loaded.  Like API[88], this port
 * has nowhere to keep a per-character clip pool, so the parse result is
 * released again -- what it buys is that a missing or unparseable clip is
 * reported at the moment the script asks for it, not silently later. */
static int preload_character_clip(const char *dir, const char *name)
{
    char want[256];
    snprintf(want, sizeof(want), "%s%s.aia", dir, name);
    int wlen = (int)strlen(want);
    const char *found = NULL;
    int n = game_ahf_entry_count();
    for (int i = 0; i < n; i++) {
        const char *pth = game_ahf_entry_path(i);
        if (!pth) continue;
        int plen = (int)strlen(pth);
        if (plen >= wlen && strcasecmp(pth + plen - wlen, want) == 0) { found = pth; break; }
    }
    if (!found) return 0;
    AoaClip clip;
    memset(&clip, 0, sizeof(clip));
    if (aoa_parse_iani(found, &clip) != 0) return 0;
    AoaAnim tmp;
    memset(&tmp, 0, sizeof(tmp));
    tmp.clip_count = 1;
    tmp.clips = (AoaClip *)malloc(sizeof(AoaClip));
    if (tmp.clips) { *tmp.clips = clip; aoa_anim_free(&tmp); }
    return 1;
}

static void api_242(asb_script_t *s)   /* [242] FUN_8c025230  set_player_character_and_preload_animset */
{
    /* DC: pops 1 int (character selector: 3=Jack, 2=Angela -- any
     * other value is a silent no-op) and forwards to FUN_8c111f9c,
     * which does 2 things: (1) calls FUN_8c111f5e(0x8c2e1a14, 0 or 1)
     * -- see API[243] below, this writes `_DAT_8c2e1a3c` (0=Jack/
     * 1=Angela), the exact **active-character selector** this doc's
     * gadget-wheel investigation already ground-truthed independently
     * (`_DAT_8c2e1a3c = active character`) -- confirming both findings
     * agree on the same field and encoding, and identifying API[242] as
     * the writer that investigation never found. (2) Depending on the
     * current game mode (`FUN_8c073980()` -> `DAT_8c14b61c`, written
     * only by FUN_8c073870/FUN_8c073904 and set from scripts via
     * API[224]), preloads a whole named set of `.AIA` animation clips
     * for that character via `FUN_8c0bdaac` -- the confirmed real
     * `.AIA`/`IANI` loader this project's animation-format
     * investigation already ground-truthed.
     *
     * The name operands are `"Jack\"` / `"Angela\"` (ROM 0x8c140980 /
     * 0x8c1409c8, read byte-for-byte) -- **directory** prefixes with a
     * trailing backslash, matching the `OBJECT\<dir>\<name>` convention
     * used everywhere else in this port, so FUN_8c0bdaac(char, slot,
     * "Jack\", "Straight") builds the path `Jack\Straight`.
     *
     * **CORRECTED 2026-07-31 (todo.md entry 19)**: an earlier version of
     * this comment had the two modes' meanings inverted, calling mode 6
     * the "on-foot movement" mode by matching its number against another
     * subsystem's mode numbering (the camera cluster demonstrably has
     * its own unrelated mode 5) instead of against the game's own data.
     * The gating is:
     *
     *   mode 6 = the MOTORBIKE / outdoor riding mode -- preloads 20
     *     locomotion clips (`Straight`, `StraightTurnRight/Left` +4 lean
     *     variants, `Forward`, `ForwardTurnRight/Left` +4 lean variants,
     *     `BothFeetOnGround`, and index 0x13 = `Jump`, previously left
     *     unnamed as &DAT_8c140b6c).
     *   mode 5 = the ON-FOOT mode -- preloads 22 clips instead, an
     *     idle/ready + combat hit-reaction set (`HeadStraight`, `Ready`,
     *     `StandWallLeft/Right` +`HW` variants, `CrouchStandWallLeft/
     *     Right` +`HW` variants, `HitFront1`-`3` each with `_1`/`_2`/
     *     `_3` sub-poses, `HitBack1`-`3`).
     *
     * Five independent axes agree: leaning and "both feet on the ground"
     * are motorcycle verbs while wall-cover and hit reactions are not;
     * API[224] selects mode 6 in exactly LICENCE_x01 (the riding test of
     * each licence) plus every *_AP_OUT / *_FA / *_BA level and mode 5
     * in LICENCE_x02/03/04 plus the HQ/MALL/LAB interiors; only the
     * mode-6 levels carry a BIKE or CARS asset folder; the mode-6 clips
     * exist under FACTORYAREA/ and BEACHAREA/ as well as HERO/ while the
     * mode-5 clips exist under HERO/ only; and BIKEJACK.AOB is present in
     * precisely BEACHAREA, FACTORYAREA, RACE and the seven *_AP_OUT
     * levels and nowhere else. S14_FA (mode 6) also carries the strings
     * 'JackOnBike', 'BikeJack', 'SpeedMeter' and 'Kph'.
     *
     * 154 real corpus call sites across 66 scripts, every one of them
     * passing the literal 3 (Jack). Ground-truthed via FUN_8c025230/
     * FUN_8c111f9c/FUN_8c111f5e/FUN_8c0bdaac. Not implemented on this
     * port (this port's animation system loads clips on demand by
     * explicit name rather than a mode-gated preload set), so pop the
     * value to keep the stack balanced. The clip list above is kept as a
     * usable index: 42 clips with their exact on-disk filenames, split
     * into the two sets the game itself preloads.
     *
     * IMPLEMENTED 2026-08-19 (todo.md (258)).  "Not implemented on this
     * port" is retracted: the character selector is real state either
     * way, and the mode-gated preload maps directly onto the `.AIA`
     * loader API[88] already uses.  The 42 names above were re-derived
     * from FUN_8c111f9c independently for this pass and matched, and 8
     * of them were checked against the shipped archive.
     *
     * One half of each gate is NOT reproduced: the DC also loads a set
     * when flag bank 0xbd index 3 is set, regardless of mode.  This port
     * has no such bank, so a set the DC would load via the flag is
     * skipped here rather than faked. */
    int sel = asb_pop_int(s);
    const char *dir;
    if      (sel == 3) { dir = "Jack\\";   g_asb_active_character = 0; }
    else if (sel == 2) { dir = "Angela\\"; g_asb_active_character = 1; }
    else return;   /* DC: any other selector is a silent no-op */

    int mode = game_mode_get();
    int want_bike  = (mode == 6);
    int want_cover = (mode == 5);
    if (!want_bike && !want_cover) {
        fprintf(stderr, "[asb] set_player_character: %s (mode %d -- no animset preloaded)\n",
                g_asb_active_character ? "Angela" : "Jack", mode);
        return;
    }

    const char *const *set = want_bike ? k_animset_bike : k_animset_cover;
    int count = want_bike ? (int)(sizeof(k_animset_bike)  / sizeof(k_animset_bike[0]))
                          : (int)(sizeof(k_animset_cover) / sizeof(k_animset_cover[0]));
    int ok = 0;
    for (int i = 0; i < count; i++)
        ok += preload_character_clip(dir, set[i]);
    fprintf(stderr, "[asb] set_player_character: %s, preloaded %d/%d %s clips\n",
            g_asb_active_character ? "Angela" : "Jack", ok, count,
            want_bike ? "bike" : "cover");
}

static void api_243(asb_script_t *s)   /* [243] FUN_8c02525c  set_active_character (tentative) */
{
    /* DC: pops 1 int (0=Jack, 1=Angela) and forwards it, plus the
     * fixed base `0x8c2e1a14`, to FUN_8c111f5e (now traced, was
     * "untraced" in an earlier pass): writes `*(0x8c2e1a14+0x28)`
     * -- i.e. `_DAT_8c2e1a3c`, **the exact active-character selector
     * this doc's gadget-wheel investigation already ground-truthed**
     * ("`_DAT_8c2e1a3c` = active character (0=Jack/nonzero=Angela)")
     * -- and also selects one of 2 fixed animation-name-table globals
     * (`0x8c246344` for Jack, `0x8c246b44` for Angela) into
     * `_DAT_8c246340`, presumably feeding whatever later resolves a
     * short logical animation name (e.g. "Ready") into that
     * character's own full clip-name string. This is the same setter
     * API[242] above calls as its own first step, before the larger
     * animation-preload work -- API[243] is the plain, standalone
     * version. Ground-truthed via FUN_8c02525c/FUN_8c111f5e; see
     * API[242] above for the shared writeup. Not implemented on this
     * port (this port's character selection isn't gated through this
     * exact field), so pop the value to keep the stack balanced
     * (previous stub already did this correctly -- label-only fix). */
    /* IMPLEMENTED 2026-08-19 (todo.md (258)).  This writes the same
     * selector API[242] writes -- FUN_8c111f5e is literally the call
     * API[242] makes as its own first step -- so both now share
     * `g_asb_active_character`.  The DC additionally swaps a per-character
     * animation-name table (`_DAT_8c246340` <- 0x8c246344 / 0x8c246b44);
     * this port resolves clip names by path instead, so the selector alone
     * carries the same information. */
    int v = asb_pop_int(s);
    g_asb_active_character = (v != 0);
}

static void api_244(asb_script_t *s)   /* [244] FUN_8c025288  set_player_context_mode (tentative) */
{
    /* DC: pops (int, x, y, z, mode) and dispatches into
     * FUN_8c110804(0x8c2e1a14, mode, data, mode) -- `0x8c2e1a14` is
     * the same fixed player-context base API[242]/[243] above already
     * write the confirmed active-character field (`+0x28`) into. The
     * callee writes `mode` into a dedicated context field (`+0x2a8`)
     * and stores a companion data value (`+0x2ac`, or clears `+0x2c4`
     * for mode `4`) -- but only when `mode` actually *changes* from
     * its current value (a real dedup guard, not a bug), across 4
     * recognized modes (`1`-`4`; anything else falls through to a
     * generic `else` branch). Reads as a real player-context state-
     * mode setter (plausibly gameplay-input-lock/camera-mode/weapon-
     * mode-adjacent, matching this struct's already-documented `+0x34`
     * possess flag and `+0x28` character selector), but the exact
     * meaning of each of the 4 modes and the associated (int, vec3)
     * payload wasn't individually resolved this pass -- heavy SH4
     * paired-single float-register noise in the decompile makes the
     * (int, x,y,z) grouping ambiguous without deeper hand-disassembly.
     * 145 real corpus call sites across 45 scripts. Ground-truthed via
     * FUN_8c025288/FUN_8c110804. No such player-context system exists
     * on this port, so pop shape was already correct (label-only
     * fix). */
    asb_pop_int(s); asb_pop_float(s); asb_pop_float(s); asb_pop_float(s); asb_pop_int(s);
}

static void api_245(asb_script_t *s)   /* [245] FUN_8c025320  force_void_room_state (tentative) */
{
    /* DC: takes no VM operand — a trivial one-field flag setter
     * (`_DAT_8c2e1d6c = 1`). Traced the flag's own consumer this round
     * (`FUN_8c04ec14`, the per-frame room-membership tracker): it does
     * a collision-mesh room lookup every frame and, when the resolved
     * room id equals the sentinel `0xff` ("outside every defined
     * room"), sets this exact flag. So this API forces that "not
     * currently in any room" state directly, without waiting for the
     * per-frame tracker to detect it naturally — plausibly a scripted
     * bootstrap/reset call for scenes that haven't loaded real room
     * geometry yet. 2 real corpus call sites (`5060HZ.ASB`/
     * `MAINMENU.ASB`, both pre-gameplay/settings-style screens,
     * consistent with "no real room exists here yet"). Ground-truthed
     * via FUN_8c025320/FUN_8c04ec14. Correct empty shape already. */
    (void)s;
}

static void api_246(asb_script_t *s)   /* [246] FUN_8c02533c  hero_move_to_object(obj, angle) */
{
    /* CORRECTED 2026-08-07: was "show_subtitle_variant_b". FUN_8c10b000 is
     * not a subtitle primitive — see the hero-action block above for the
     * full ground truth. This is the simplest member of the family:
     * pop angle (degrees, HERO_ANGLE_ANY = -99999.0f) and an object,
     * take the object's world position via FUN_8c09aeb2, and start
     * mode 1 with no second position (r6 = 0), scheme 5, duration 0.
     * 0 corpus call sites, so this correction is a documentation fix
     * with no runtime effect — kept wired anyway for consistency with
     * its six used siblings. */
    asb_pop_float(s);
    int32_t obj = asb_pop_int(s);
    asb_hero_action_begin(s, obj, 1);
}

static void api_247(asb_script_t *s)   /* [247] FUN_8c0253c0  resolve_estile_font_entry(index) (tentative) */
{
    /* DC: pops 1 int (font index), resolves the Font_Estile font
     * resource and a per-index font-table entry via FUN_8c0809ec.
     * Ground-truthed via FUN_8c0253c0 (todo.md's "Block 2 deep pass,
     * batch 9" find). No font-resolution system exists on this port, so
     * pop the value to keep the stack balanced (previous stub popped
     * nothing — same bug class as API[397] etc.). */
    asb_pop_int(s);
}

static void api_248(asb_script_t *s)   /* [248] FUN_8c02559c  hero_move_to_object_mode(...) */
{
    /* CORRECTED 2026-08-07: was "show_dialogue_text_variant". The stub's
     * own note below was right to flag low confidence — the type-5
     * constant it worried about is the input SCHEME to restore, not a
     * text type, and FUN_8c10b000 is the hero scripted-action starter
     * (see the block above api_162). Mode is the last-popped int + 2.
     * 16 corpus call sites. Retained verbatim for the record:
     *
     * DC: pops (mode, index, float, ref), resolves the ref via
     * `FUN_8c055508` (the same animation-frame/asset lookup `API[249]`'s
     * comment already cites), computes a scaled/toggling float via a
     * chain of squared-then-add-or-subtract branches (exact formula not
     * disentangled), then forwards into `FUN_8c10b000` with a literal
     * type constant `5` — the SAME shared multi-branch text/dialogue
     * dispatcher `API[240]`/`[246]`/`[249]` (subtitle rendering) and
     * `API[250]` (also type `5`, see that stub's own honest note that
     * `FUN_8c10b000`'s branches "are NOT fully disentangled") already
     * use. Given the shared dispatcher and type constant, this is very
     * likely another member of the subtitle/dialogue-text cluster, but
     * — consistent with `API[250]`'s own caveat — the type-5 branch
     * itself isn't confirmed to be the subtitle path specifically, so
     * this is flagged low confidence rather than asserted. 6 real
     * corpus call sites e.g. `ANGELA_F1_AS.ASB`/`S05_LAB_AS.ASB`.
     * Ground-truthed via FUN_8c02559c/FUN_8c055508/FUN_8c10b000. No
     * such system exists on this port, so pop the correct shape
     * (previous stub already did this correctly — label-only fix). */
    asb_pop_int(s);
    asb_pop_int(s);
    asb_pop_float(s);
    int32_t obj = asb_pop_int(s);
    asb_hero_action_begin(s, obj, 1);
}

static void api_249(asb_script_t *s)   /* [249] FUN_8c02573c  hero_move_to_point_mode(...) */
{
    /* CORRECTED 2026-08-07: was "show_subtitle_variant_c". Same family
     * as API[246]/[248]/[250] — see the hero-action block above api_162.
     * The widest member: 4 floats, so it takes an explicit destination
     * rather than only an object handle. Mode is the last-popped int + 2,
     * scheme 5. 8 corpus call sites. Pop shape below was already right
     * and is unchanged; only the label and the completion callback are
     * new. */
    asb_pop_int(s); asb_pop_int(s);
    asb_pop_float(s); asb_pop_float(s); asb_pop_float(s); asb_pop_float(s);
    int32_t obj = asb_pop_int(s);
    asb_hero_action_begin(s, obj, 1);
}

static void api_250(asb_script_t *s)   /* [250] FUN_8c025850  hero_move_beside_object(obj, dist, angle, ...) */
{
    /* CORRECTED 2026-08-07 — and the open question this stub honestly
     * raised is now answered, in the direction it suspected: FUN_8c10b000
     * is NOT the subtitle primitive, for ANY of its callers. It is the
     * hero scripted-action starter; see the block above api_162. The
     * "type selector" this comment calls param_9 is the mode (0..5) and
     * the literal 5 it saw is the input scheme to restore, a different
     * argument entirely. The FUN_8c10bf4c branch it spotted at modes 2/3
     * fits: this API uses exactly those modes, and it really does touch
     * the player-reset routine, because the hero is what moves.
     *
     * This is the family's workhorse — 114 of the 154 corpus call sites.
     * The script pushes (object, standoff_distance, angle, 0, timed):
     * the handler resolves the object via FUN_8c055508, takes its world
     * position, forces the hero's own current Y so the move stays level,
     * then offsets by 64.0 along whichever axis a per-object byte selects
     * and by a further +-10.0 chosen by comparing against the tracked
     * hero position (_DAT_8c2e1a64/68/6c) — i.e. approach the NEAR side.
     * `timed` picks mode 3 (duration 12 frames) over mode 2 (untimed).
     *
     * Retained for the record, including its own correct doubt:
     *
     * DC: pops (int, int, float, int, int) and does substantial dense
     * FPU-paired-single math (comparing against the confirmed tracked-
     * hero-position globals `_DAT_8c2e1a64`/`_DAT_8c2e1a68`, and
     * resolving an object handle via `FUN_8c055508`) before calling
     * **`FUN_8c10b000`** with a hardcoded type selector `5`.
     * **Correction/nuance to this file's dozens of existing
     * "FUN_8c10b000 = the subtitle-rendering primitive" comments**:
     * `FUN_8c10b000` is a genuinely large (626-line), multi-branch
     * dispatcher selecting behavior by its own `param_9` (the type
     * selector) -- e.g. `param_9 == 2 || param_9 == 3` calls
     * `FUN_8c10bf4c`, the confirmed player spawn/respawn state-reset
     * routine (`todo.md`'s "Inventory / gadget wheel" Follow-up),
     * while other branches touch `FUN_8c098d44` (the confirmed path-
     * point lookup) and `FUN_8c0d6462` (the confirmed effect-spawn
     * primitive). This API's own call uses type `5`, which does
     * **not** hit the player-reset branch (`2`/`3`) -- so this specific
     * call is neither confirmed "subtitle render" nor "player
     * respawn," just some 3rd/4th behavior of the same shared
     * dispatcher, not individually traced this pass. The existing
     * subtitle-cluster characterization elsewhere in this file may
     * still be correct for *those* specific call sites (which likely
     * use a different type value) -- flagging this as a genuine open
     * question rather than asserting either label is wrong, since
     * fully disentangling all of `FUN_8c10b000`'s branches was beyond
     * this pass's scope. 85 real corpus call sites across 23 scripts.
     * Ground-truthed via FUN_8c025850/FUN_8c10b000 (partial). No such
     * system exists on this port, so pop shape was already correct
     * (label-only fix). */
    int32_t timed = asb_pop_int(s);
    asb_pop_int(s);
    asb_pop_float(s);
    asb_pop_int(s);                       /* standoff distance */
    int32_t obj = asb_pop_int(s);
    asb_hero_action_begin(s, obj, timed ? 12 : 1);   /* DC mode 3 = 12 frames */
}

static void api_251(asb_script_t *s)   /* [251] FUN_8c025a56  hero_use_ladder(ladder_obj, angle) */
{
    /* CORRECTED 2026-08-07: was "npc_move_to_angle" — it is the HERO,
     * not an NPC, and this specific member is the ladder command. It is
     * the one API in the family that names itself: FUN_8c025a56 is where
     * the string at 0x8c132e60 lives, "You cannot use HERO_ANGLE_ANY on
     * ladders, please use a valid angle." — printed via FUN_8c04ca44 when
     * the popped angle equals the -99999.0f sentinel. Mode 5 (state 0x31),
     * scheme 5, duration from a float->int conversion. 16 corpus sites.
     *
     * It is also the only member of the seven that returns anything: at
     * 0x8c025ae6 it pushes FUN_8c10b000's own return value, which is 1
     * when the action was accepted and 0 when an early gate rejected it.
     * The `-1` this stub used to push was invented alongside the NPC
     * label; it happened to read as truthy, so the arity was right and
     * the value wrong. Pushing 1 here because this port accepts every
     * request — it has none of the gates that can return 0. */
    asb_pop_float(s);            /* angle, degrees; -99999.0f = HERO_ANGLE_ANY */
    int32_t obj = asb_pop_int(s);
    asb_hero_action_begin(s, obj, 1);
    asb_push_int(s, 1);
}

static void api_252(asb_script_t *s)   /* [252] FUN_8c025b20  hero_move_to_object_scheme(obj, angle, scheme) */
{
    /* CORRECTED 2026-08-07: was "show_subtitle_variant_d". Same family
     * (see the block above api_162). What sets this member and API[253]
     * apart from the other five is that the FIRST popped int is not a
     * mode — it is written straight to ctx+0x370, the INPUT SCHEME the
     * engine installs when the action completes. Everywhere else that
     * argument is the literal 5; here the script chooses it, out of the
     * ~24 schemes FUN_8c08dce8 can build. Mode is fixed at 0.
     * 0 corpus call sites, so this is documentation plus consistency. */
    asb_pop_int(s);              /* input scheme to restore afterwards */
    asb_pop_float(s);
    int32_t obj = asb_pop_int(s);
    asb_hero_action_begin(s, obj, 1);
}

static void api_253(asb_script_t *s)   /* [253] FUN_8c025bac  hero_move_to_object_scheme + 1 arg */
{
    /* CORRECTED 2026-08-07: was "show_subtitle_variant_e". API[252]'s
     * four-argument sibling, identical shape down to the script-chosen
     * input scheme in the first popped int; the extra int is consumed by
     * FUN_8c025bac before the shared call. 0 corpus call sites. */
    asb_pop_int(s);              /* input scheme to restore afterwards */
    asb_pop_float(s);
    asb_pop_int(s);
    int32_t obj = asb_pop_int(s);
    asb_hero_action_begin(s, obj, 1);
}

static void api_254(asb_script_t *s)   /* [254] set_subtitle_box_position (tentative) — FUN_8c025c40 */
{
    /* DC: pops 3 floats (x,y, + a 3rd unused/reserved by this variant),
     * forwards to FUN_8c0ff994(0x8c2e1a14, buffer) — same subtitle-
     * cluster player-context global as API[240]/[246]/[249]/[252]/[253]/
     * [255]. Structural sibling of the immediately-following, already-
     * documented API[255] (`FUN_8c0ffb94`): both mirror the popped (x,y)
     * into the identical 3 buffered field-pairs on the subtitle-render
     * struct and both read the same nested render-context chain into the
     * confirmed text-render primitive `FUN_8c10b000`. The one concrete
     * difference: API[255]'s callee first *eases* the current position
     * toward the target via 3 calls to an interpolate-toward helper
     * (`FUN_8c0a78f0`) before mirroring it; this API's callee
     * (`FUN_8c0ff994`) mirrors the popped values directly with no easing
     * step at all — i.e. this is the "snap/reset the subtitle box
     * position immediately" variant, `API[255]` is the "ease toward a
     * new position" variant. 13 real corpus call sites, e.g.
     * `LEILA_OFFICE.ASB`. Ground-truthed via FUN_8c025c40/FUN_8c0ff994;
     * see API[255] below for the shared cluster context. No subtitle
     * system exists on this port, so the existing 3x asb_pop_float shape
     * is already correct (label-only fix).
     *
     * BLOCKER RETRACTED 2026-08-20 (todo.md (282)): "No subtitle system
     * exists on this port" is false -- src/txt_loader.c parses the
     * subtitle grammar and src/ui_text.c's draw_subtitle_track() renders
     * a live track (API[597]/[598] drive it). What is missing is only a
     * settable box ORIGIN: the renderer hardcodes the DC's 640x480
     * constants. Wiring this means storing the popped (x,y) and
     * offsetting that draw.
     *
     * IMPLEMENTED 2026-08-20. draw_subtitle_track() now reads the origin out
     * of ui_text.c instead of its two literals, and this is the snapping
     * variant (`ease = 0`) with API[255] the easing one. LIFO pop order: the
     * DC's wrapper takes the 3rd call-site argument off the stack first, so
     * the reserved value is popped first and x last -- the same order the
     * neighbouring 3-float APIs in this cluster use. */
    (void)asb_pop_float(s);            /* 3rd argument, unused by this variant */
    float y254 = asb_pop_float(s);
    float x254 = asb_pop_float(s);
    ui_text_set_subtitle_origin(x254, y254, 0);
}

static void api_255(asb_script_t *s)   /* [255] FUN_8c025c80  ease_subtitle_box_position (tentative) */
{
    /* DC: pops 3 floats, forwards a computed buffer to
     * FUN_8c0ffb94(0x8c2e1a14, buffer) — same subtitle-cluster global
     * as API[240]/[246]/[249]/[252]/[253]. Ground-truthed via
     * FUN_8c025c80. Pop the 3 values (previous stub popped nothing —
     * same bug class as API[397] etc.).
     *
     * IMPLEMENTED 2026-08-20 alongside API[254], as its easing twin: same
     * destination, reached over several frames rather than at once. See
     * ui_text.h for what is exact here (the destination) and what is not
     * (the rate). */
    (void)asb_pop_float(s);            /* 3rd argument */
    float y255 = asb_pop_float(s);
    float x255 = asb_pop_float(s);
    ui_text_set_subtitle_origin(x255, y255, 1);
}

static void api_256(asb_script_t *s)   /* [256] FUN_8c025cc0  set_player_heading(angle) (tentative) */
{
    /* DC: pops 1 float, scales it by a fixed constant (`DAT_8c025cf8`,
     * plausibly a degrees-to-BAMS conversion factor) and forwards it to
     * `FUN_8c09acc8`, which now IS fully traced: it treats the value as
     * a 0..65536 BAMS angle, converts to radians (`* 2*pi / 65536`), and
     * writes a fresh Y-axis rotation matrix directly into the confirmed
     * player-object handle's transform sub-struct at `_DAT_8c2e1a38+8`
     * — `row0=[cos,0,-sin]`, `row1=[0,1,0]`, `row2=[sin,0,cos]`, which
     * lines up exactly with this project's own ground-truthed 3×4 row-
     * major matrix convention (`AGENTS.md`): rows 0/1/2 at `m[0..2]`/
     * `m[4..6]`/`m[8..10]`, translation columns `m[3]`/`m[7]`/`m[11]`
     * untouched. So this snaps the player's yaw/heading to an absolute
     * angle without moving or affecting pitch/roll — a scripted "make
     * the player face this direction" call, plausible for cutscene/
     * dialogue setup beats. Ground-truthed via FUN_8c025cc0/
     * FUN_8c09acc8.
     *
     * 2026-07-25 update: IMPLEMENTED, and the previous closing claim
     * ("No player transform exists on this port to write into") is
     * RETRACTED — `asb_get_player_slot()` has tracked the player's
     * objman slot since the API[14]/API[241] possess-as-player work,
     * and `GameObject.rot[1]` is this port's yaw. Surfaced by
     * `tools/wiring_inventory.py`.
     *
     * Two things had to line up to make this safe, and both check out:
     *
     * 1. UNIT. The DC scales by `DAT_8c025cf8` into BAMS and converts
     *    back to radians inside `FUN_8c09acc8`; the script-visible unit
     *    is what matters here, and scanning every one of the 12 real
     *    corpus call sites for the pushed literal gives 270, 97, 71, 0,
     *    -80 — a clean degrees range, not radians (0..6.28) and not raw
     *    BAMS (0..65536). So: degrees, converted here directly to
     *    radians, skipping the DC's BAMS round-trip entirely.
     *
     * 2. HANDEDNESS. The DC's rotation is `row0=[cos,0,-sin]`,
     *    `row1=[0,1,0]`, `row2=[sin,0,cos]` for a positive yaw --
     *    independently re-derived 2026-08-03 from the euler->3x4 builder
     *    at 0x8c011434, which agrees with FUN_8c09acc8 term for term.
     *
     *    2026-08-03 CORRECTION: this paragraph used to claim `object.c`
     *    matched that term for term and that no sign flip was needed.
     *    That was true when written, but the row-vector matrix fix
     *    (todo.md (39)) deliberately rewrote object.c's root build
     *    TRANSPOSED to keep placement bit-identical -- which mirrored
     *    every Y rotation, so `object.c` had since been the DC's
     *    row0=[cy,0,+sy]/row2=[-sy,0,cy], i.e. Port(+b) == ROM(-b), and
     *    this call really was facing scripted actors backwards. object.c
     *    now uses the ROM terms verbatim, so the claim holds again --
     *    but by repair, not by luck. Degrees->radians below is
     *    unaffected; only the sign of the resulting yaw was ever wrong. */
    float angle_deg = asb_pop_float(s);

    GameObject *player = asb_resolve_obj(asb_get_player_slot());
    if (player) {
        player->rot[1] = angle_deg * (float)M_PI / 180.0f;
    }
}

static void api_257(asb_script_t *s)   /* [257] FUN_8c025d0c  set_player_visible_flag (tentative) */
{
    /* DC: confirmed genuine no-op in terms of VM operands — takes none
     * (void void) — sets a byte flag on the confirmed player-object
     * handle (_DAT_8c2e1a38+3 = 1), a clean enable/disable pair with
     * API[258] below (candidates: "player targetable by AI"/"player
     * visible on radar", not disambiguated). Ground-truthed via
     * FUN_8c025d0c. Correct empty shape already. */
    (void)s;
}

static void api_258(asb_script_t *s)   /* [258] FUN_8c025d1e  clear_player_visible_flag (tentative) */
{
    /* DC: takes no VM operand — sets _DAT_8c2e1a38+3 = 0, the disable
     * counterpart to API[257] above. Ground-truthed via FUN_8c025d1e.
     * Correct empty shape already. */
    (void)s;
}

static void api_259(asb_script_t *s)   /* [259] FUN_8c025448  focus_scene_element (tentative) */
{
    /* DC: pops 3 ints and forwards into FUN_8c0a6e7c(item_index, count,
     * value) -- ground-truthed as a real notify/focus trigger operating on
     * the confirmed ITEM-placement runtime table (DAT_8c150dec/
     * DAT_8c150df0, 0xc-byte stride, populated by the AGD ITEM-tag loader
     * FUN_8c0c19d0 -- see docs/formats.md's AGD section). Looks up the
     * indexed entry's live object (or falls back to the player's own
     * position if none), copies a focus position, briefly switches to mode
     * 0xf ("reduced control", the same shared bucket documented for the
     * gadget wheel/melee hit-reaction) and forces one extra frame update
     * via FUN_8c04efe0 before restoring the previous mode. NOT
     * pickup-specific despite the table's name: a corpus scan (82 real
     * callers) found the large majority are in a previously-unnoted
     * "<LEVEL>_AS.ASB" script category (a 2nd top-level script per level,
     * separate from the main <LEVEL>.ASB), called repeatedly for ambient/
     * environmental objects (car lifts, doors, cutscene triggers) with
     * zero item/pickup-named strings anywhere nearby -- so the ITEM table
     * covers a broader class of "placed, indexable, focus-able scene
     * elements" than just collectible items; treat this as
     * notify_and_focus_item_table_entry(index, count, value), not a
     * pickup-only call. The callee's C signature has a 4th (array)
     * parameter this call site never supplies -- likely just Ghidra
     * over-generalizing a single-entry call, not confirmed with certainty;
     * not implemented on this port (no ITEM-table loader exists in
     * src/agd_loader.* yet). Correct pop shape already, comment-only. */
    asb_pop_int(s);
    asb_pop_int(s);
    asb_pop_int(s);
}

static void api_260(asb_script_t *s)   /* [260] FUN_8c025484  show_dialogue_choice_menu (tentative, low confidence) */
{
    /* DC: pops 6 ints, forwards to FUN_8c0a6fc4 — a genuinely new
     * dialogue subsystem member: resolves a ref via the confirmed
     * `FUN_8c055508` asset lookup, builds a positioned array of `N`
     * option entries (count/duration pair stored per-slot), computes a
     * world position from either the confirmed player transform
     * (`_DAT_8c2e1a38+8`) or a named actor's, then forwards into the
     * SAME shared text/dialogue dispatcher `FUN_8c10b000` (type `5`)
     * that `API[240]`/`[246]`/`[249]`/`[248]`/`[250]` all use. Unlike
     * those (single subtitle lines), this one sets up an *array* of
     * options with a shared camera-relative anchor (`_DAT_8c25ab90 =
     * _DAT_8c2055d0`, the confirmed camera-slot-0 position) — reads as
     * a multi-choice dialogue/response-menu setup, distinct from both
     * the passive subtitle system and the blocking modal message box
     * (`API[351]`/`[352]`). Exact per-field roles not fully
     * disentangled — flagged low confidence. 2 real corpus call sites
     * (`S22_GS_AS.ASB`/`S37_39_MALL_MF.ASB`). Ground-truthed via
     * FUN_8c025484/FUN_8c0a6fc4/FUN_8c10b000. No such dialogue-choice
     * system exists on this port, so pop the 6 values (previous stub
     * already did this correctly — label-only fix). */
    asb_pop_int(s);
    asb_pop_int(s);
    asb_pop_int(s);
    asb_pop_int(s);
    asb_pop_int(s);
    asb_pop_int(s);
}

static void api_261(asb_script_t *s)   /* [261] FUN_8c0254e4  multi-object query */
{
    /* DC: pops 6 values (int,int,int,int,ref,int in call order), resolves up
     * to 3 of them via the known `get_object_ref` (`FUN_8c0567f8`), and
     * combines everything through an untraced `FUN_8c092668` — reads like a
     * multi-criteria object query/proximity search, pushes 1 int result.
     * Ground-truthed via FUN_8c0254e4; `FUN_8c092668` itself not resolved,
     * so the real result can't be computed — pop the correct shape and push
     * a -1 "no match" sentinel instead of leaving the stack unbalanced
     * (previous stub did neither, same bug class as API[397] etc.). */
    asb_pop_int(s);
    asb_pop_int(s);
    asb_pop_int(s);
    asb_pop_int(s);
    asb_pop_ref(s);
    asb_pop_int(s);
    asb_push_int(s, -1);
}

static void api_262(asb_script_t *s)   /* [262] FUN_8c025d34  trigger_global_particle_effect(id) (tentative) */
{
    /* DC: pops 1 int, forwards it to the already-documented particle-effect
     * family (FUN_8c0e61c0) applied to a fixed global rather than a
     * per-object field. Ground-truthed via FUN_8c025d34. No particle system
     * exists on this port to drive, so just pop to keep the stack balanced
     * (previous stub popped nothing — same bug class as API[397] etc.). */
    asb_pop_int(s);
}

static void api_263(asb_script_t *s)   /* [263] FUN_8c025d60  get_player_target_record */
{
    /* DC: pushes *(int*)(_DAT_8c2e1a38 + 0x1ec) — the player object's
     * perception-target record. Pops nothing. Ground-truthed via
     * FUN_8c025d60.
     *
     * CORRECTED 2026-07-31 — was `get_player_lighting_handle`; see
     * API[177] above and API[330] below. `+0x1ec` is a target record,
     * not a light. **0 corpus call sites**, so the pushed value is
     * unobservable; the -1 sentinel is kept. The one part of the old
     * comment that still holds: pushing *something* is required, since
     * the original stub neither popped nor pushed and corrupted the
     * caller's stack (same bug class as API[397]/[399]/[415]/[444]/
     * [490]). */
    asb_push_int(s, -1);
}

static void api_264(asb_script_t *s)   /* [264] FUN_8c025d7c  get_flag_inv */
{
    asb_push_int(s, 0);
}

static void api_265(asb_script_t *s)   /* [265] FUN_8c025dac  set_hit_reaction_override (tentative) — FUN_8c025dac -> DAT_8c15211c */
{
    /* DC: pops 1 int, stores it verbatim into DAT_8c15211c — corrected
     * from "no other traced reader": it IS read, by FUN_8c10e8b6 (the
     * central per-object damage-application function, see API[267]'s
     * corrected finding below), which force-overrides its own hit-type
     * selector to a fixed "type 2" whenever this flag is set. Type 2
     * skips the normal knockdown/stagger hit-reaction setup
     * (FUN_8c0ff4dc + fields +0x2d4/+0x2e8/+0x2e4/+0x2dc) and, if the
     * target is already in state 0xc/0xd (staggered/dead), returns
     * before applying the hit at all — but does NOT block HP loss or
     * death for a target in a normal state, so this is NOT a blanket
     * invulnerability toggle; better read as "suppress hit-reaction/
     * stagger replay", exact game-facing purpose still tentative.
     * Ground-truthed via FUN_8c025dac -> FUN_8c10e8b6 (2026-07-16
     * damage-system trace, see todo.md's HP-investigation Follow-up 6).
     * Pop to keep the stack balanced (previous stub popped nothing —
     * same bug class as API[397] etc.); not implemented since this
     * port's damage pipeline (FUN_8c10e8b6's port-side equivalent)
     * doesn't exist yet. */
    asb_pop_int(s);
}

static void api_266(asb_script_t *s)   /* [266] FUN_8c025dc4  set_damage_immunity_flag (was mislabeled "set_anim_speed") */
{
    /* DC: pops 1 int, stores it straight into DAT_8c14ada4 — one of 3
     * ANDed gate conditions on FUN_8c10e8b6's whole damage-application
     * branch (nonzero here suppresses damage globally, regardless of
     * the other two gates: the target's own obj+0x28 flag and flag
     * bank 0xbd bit 6, the latter set only by the Extras/gallery
     * progression-tier advancer's final tier — see todo.md's HP
     * investigation, Follow-up 9). Corpus-scanned every real .ASB
     * script for CALL_API 266: zero hits — no script in this build
     * actually calls it, so this is a real but currently-dead toggle,
     * not an active gameplay mechanic. "set_anim_speed" had no basis
     * in the decompile. Correct empty shape already (pop only, no
     * return), no fix needed there. */
    asb_pop_int(s);
}

static void api_267(asb_script_t *s)   /* [267] apply_stat_delta_to_current_context(amount) (tentative) — FUN_8c025de8 -> FUN_8c1125b0 */
{
    /* DC: pops 1 float, forwards it to FUN_8c1125b0 against the fixed
     * "current context" struct 0x8c2e1a14 — corrected from the earlier
     * "subtitle-cluster" mislabel (that guess only followed the shared
     * global address, not what FUN_8c1125b0 actually does). Re-traced
     * FUN_8c1125b0 in full for the 2026-07-16 HP-investigation pass
     * (todo.md "Follow-up 6"): it adds its float argument into the
     * target struct's `+0x9c` field and clamps the result against
     * `+0x98`, i.e. a generic "adjust a clamped stat, e.g. HP" utility.
     * The exact same function, called with a real per-object pointer
     * instead of the fixed 0x8c2e1a14 global, is also the core of
     * FUN_8c10e8b6 — confirmed to be the central damage-application
     * function (negative delta = damage; the target's `+0x9c` reaching
     * 0.0 triggers FUN_8c102c98, confirmed as the death handler: sets
     * state `+0x198=0xd`, plays a death animation via FUN_8c08e704).
     * Health's item-use callback (FUN_8c0901d8, found the same pass)
     * calls this identical FUN_8c1125b0 with a *positive* delta before
     * consuming the item — strong, now cross-corroborated evidence this
     * whole family is the real HP apply/heal/damage system, closing
     * most of the open HP question from six earlier, unrelated
     * investigation angles. This specific API's 0x8c2e1a14 target means
     * it affects whatever object is currently the "active context" (the
     * same struct API[243]'s character-switch and the equip-display
     * code write into) rather than an explicit object argument. Not
     * implemented — this port has no HP/stat field on GameObject yet to
     * wire it into. Pop the value (previous stub popped nothing — same
     * bug class as API[397] etc.). */
    asb_pop_float(s);
}

static void api_268(asb_script_t *s)   /* [268] set_item_table_flag (tentative) — FUN_8c025e14 -> FUN_8c07ba18 */
{
    /* DC: pops 1 int (item-table-relative index), forwards to
     * FUN_8c07ba18(index, 1, index) -> resolves the per-level-relative
     * index via FUN_8c094de2 (structurally identical to the confirmed
     * FUN_8c094d98 behind API[340]/[341]/[342]'s per-level flag banks,
     * but against a DIFFERENT base table, `DAT_8c151154` rather than
     * `DAT_8c150e74` -- a 3rd, parallel per-level flag space, bank
     * `0x30`), then calls the confirmed generic bitfield primitive
     * FUN_8c070f98(0x30, bit, 1) (SET). Directly tied to the immediately
     * -following, already-documented `API[269]`/`verify_item_table_
     * position`: that function's own comment notes it "falls through to
     * `FUN_8c07ba18(index, 0)` -- an unresolved 'not found' path" on the
     * exact same primitive, just with the opposite set/clear flag (0).
     * Reads as the set-side counterpart to API[269]'s scan-and-clear-on-
     * failure logic -- i.e. this marks an item-table slot "verified/
     * found" once its position check passes. 16 real corpus call sites
     * across 9 scripts, e.g. S22_GS_AS.ASB (the same script API[269]'s
     * own comment cites for the paired API[259]->[269] call sequence).
     * Ground-truthed via FUN_8c025e14/FUN_8c07ba18/FUN_8c094de2; see
     * API[269] below for the shared AGD item-table system. No such
     * per-level flag bank exists on this port, so pop the value to keep
     * the stack balanced (previous stub already did this correctly --
     * label-only fix). */
    asb_pop_int(s);
}

static void api_269(asb_script_t *s)   /* [269] FUN_8c025e34  verify_item_table_position */
{
    /* DC: pops a lookup index; walks the entire ITEM-placement runtime
     * table (DAT_8c150dec/DAT_8c150df0, see API[259]/[614] above and
     * docs/formats.md's AGD section) and, for every live entry, compares
     * its exact position against a fixed `0x14`-byte-stride (5-field)
     * static table entry selected by the popped index -- an EXACT float
     * equality check (not a distance/radius test), so this reads as
     * "verify/find the item-table slot whose live position matches this
     * known, pre-baked coordinate," not a proximity/collision check.
     * Falls through to FUN_8c07ba18(index, 0) (an unresolved "not found"
     * path) if no entry matches after scanning the whole table. Found
     * paired with API[259] in real scripts (S22_GS_AS.ASB calls
     * `CALL_API 259` then immediately `CALL_API 269` with the same small
     * index) -- likely a companion "focus/notify, then confirm it landed
     * on the expected spot" pair used for the same broad class of placed
     * objects API[259] covers (not item-pickup-specific). Ground-truthed
     * via FUN_8c025e34. Not implemented on this port (no ITEM-table
     * loader exists in src/agd_loader.* yet). Correct pop shape already,
     * comment-only. */
    asb_pop_int(s);
}

static void api_270(asb_script_t *s)   /* [270] FUN_8c025eec  register_flag_gated_timer(a,b,x,y,c) (tentative) */
{
    /* DC: pops 5 values (int,int,float,float,int in call order),
     * forwards to FUN_8c0569ea — now traced: reads the confirmed per-
     * level flag-bank primitive (`FUN_8c07100c`, bank `0x82`); if the
     * stored value differs from the target id, registers a new 20-int-
     * stride slot in a growable table (`_DAT_8c235570` counter),
     * storing the target id, the flag key, an object handle, and a
     * computed countdown-progress ratio derived from a difficulty-
     * scaled duration constant (`50`/`60`, gated by the same
     * `DAT_8c149f5c` difficulty flag other timing code in this project
     * already uses). Reads as "if this flag-bank-82 entry hasn't
     * reached the target value yet, start a timed transition toward
     * it" — a flag-gated countdown/transition primitive. Ground-
     * truthed via FUN_8c025eec/FUN_8c0569ea/FUN_8c07100c. No such
     * transition system exists on this port, so pop the correct shape
     * (previous stub already did this correctly — label-only fix). */
    asb_pop_int(s);
    asb_pop_int(s);
    asb_pop_float(s);
    asb_pop_float(s);
    asb_pop_int(s);
}

static void api_271(asb_script_t *s)   /* [271] FUN_8c026154  reset_all_flags() */
{
    /* DC: takes no VM operand at all — forwards the calling script's own
     * pointer into FUN_8c070f60, which zeroes 2 large fixed-size buffers
     * (`0x8c235958`, 0x1840=6208 bytes; `0x8c237198`, 0x40 bytes) and sets
     * a "ready" flag (`DAT_8c14b424 = 1`).
     *
     * IDENTIFIED 2026-08-12 (todo.md (179)) — the "tentative, low confidence /
     * neither buffer's contents were identified" label is retired. Those two
     * buffers are the condition-flag banks and the numbered-byte table, i.e.
     * both of the flag spaces documented at g_asb_cond_flags. The sizes were
     * already right here; what was missing was that they name the array.
     *
     * That makes this the game's **New Game** reset: FUN_8c070f60's only other
     * caller is the boot-time engine init FUN_8c04c00c, and API[271]'s only
     * corpus caller is NEWGAME.ASB. Nothing in the ROM clears these flags per
     * level -- see asb_flags_reset. Now implemented rather than a no-op. */
    (void)s;
    asb_flags_reset_all();
}

/* API[272]/[273] are set_condition_flag/test_condition_flag on the SAME array
 * as API[322]/[323] and API[338]..[343] -- FUN_8c02616c and FUN_8c0261a8 do
 * nothing but pop and forward to FUN_8c070f98/FUN_8c07100c. See the corrected
 * block comment at g_asb_cond_flags.
 *
 * The old implementation kept its own uint32_t-per-id table and rejected any
 * bit index >= 32. A bank is 256 bits, and the corpus uses the whole width:
 * 162 of 308 set sites and 286 of 551 test sites pass a bit >= 32, up to 0xff.
 * Every one of those was a silent no-op (set) or a constant false (test) --
 * over half of the game's single busiest progression-gating API pair. */
static void api_272(asb_script_t *s)   /* [272] FUN_8c02616c  set_condition_flag(bank, bit, value) */
{
    int value = asb_pop_int(s);
    int bit   = asb_pop_int(s);
    int bank  = asb_pop_int(s);
    asb_cond_flag_set(bank, bit, value);
}

static void api_273(asb_script_t *s)   /* [273] FUN_8c0261a8  test_condition_flag(bank, bit) */
{
    int bit  = asb_pop_int(s);
    int bank = asb_pop_int(s);
    asb_push_int(s, asb_cond_flag_get(bank, bit));
}

static void api_274(asb_script_t *s)   /* [274] get_numbered_flag(id) -> value — FUN_8c0261e4 -> FUN_8c07107e */
{
    /* DC: pops 1 int (id), forwards it to FUN_8c07107e — a plain byte
     * read from a fixed-base flag-value table (`id + -0x73dc8e68`),
     * confirmed as the raw get/set counterpart of `API[275]`/
     * `set_numbered_flag` below (same table), distinct from the bit-level
     * `API[509]`/`get_flag_bit`/`API[510]`/`set_flag_bit` pair which
     * treats each entry as a 32-bit bitmask rather than a scalar value.
     * Pushes the char result back as an int. Ground-truthed via
     * FUN_8c0261e4 -> FUN_8c07107e. Pop/push shape already correct
     * (push_ref(NULL) is bit-identical to push_int(0) on this port's
     * union stack slots); switched to push_int for type clarity since the
     * real value is an int, not a pointer. FUN_8c07107e's effect not
     * implemented, so this always reports 0.
     *
     * IMPLEMENTED 2026-07-29 — the table now exists (see the numbered
     * scalar-flag block near g_asb_flags), shared with API[275]/[509]/
     * [510]. 20 corpus branches were decided by the old constant. */
    asb_push_int(s, asb_numbered_flag_get(asb_pop_int(s)));
}

static void api_275(asb_script_t *s)   /* [275] set_numbered_flag(id, value) — FUN_8c026218 -> FUN_8c071064 */
{
    /* DC: pops 2 ints (value, id), forwards them to FUN_8c071064 — a
     * plain byte write to the same fixed-base flag-value table
     * `API[274]`/`get_numbered_flag` reads from (`id + -0x73dc8e68`),
     * confirmed as its raw set counterpart (this table is also read-
     * modify-written a bit at a time by `API[509]`/`[510]`'s bit-level
     * pair, so this is a "set the whole byte" operation vs. "set one
     * bit"). No return value. Ground-truthed via FUN_8c026218 ->
     * FUN_8c071064. Pop shape already correct; FUN_8c071064's effect not
     * implemented (this scalar-flag table isn't modeled on this port).
     *
     * IMPLEMENTED 2026-07-29. Pop order confirmed against FUN_8c026218,
     * which pops the value first and the id second. */
    int value = asb_pop_int(s);
    asb_numbered_flag_set(asb_pop_int(s), value);
}

static void api_276(asb_script_t *s)   /* [276] FUN_8c026248  create_spline_instance */
{
    /* DC: pops one ref (a filename), allocates a fresh 0xf8-byte record
     * (+ a 0x1c-byte sub-record) into the global slot DAT_8c151ddc, and
     * calls FUN_8c0b7ebc(name, record) -- NOT a generic "script instance"
     * as the old label guessed (that guess was never confirmed -- the
     * callee was simply unread). FUN_8c0b7ebc is a real, cleanly-decoded
     * file loader for a previously undocumented "Spline" format: loops
     * reading a 4-byte tag, either a repeatable point-block (count(u16) +
     * flag(u16) + group_id(u32) + count*Vec3 control points) or an EOF
     * tag, hard-erroring ("In Spline file format!") on anything else --
     * see todo.md's "Biggest unknowns" row for the full byte-level
     * writeup. Checked real corpus usage: 0 of the 297 real .ASB scripts
     * call this API, so despite being real, complete, traceable code
     * (not a dead end), nothing in the shipped game actually creates a
     * spline instance -- no allocator/consumer/record layout is worth
     * modeling on this port for genuinely unused content. Pop the ref to
     * keep the VM stack balanced (the previous stub popped nothing, a
     * stack-imbalance bug of the same class fixed for API[397]/[399]/
     * [415]/[444]/[490]/[263]). */
    asb_pop_ref(s);
}

static void api_277(asb_script_t *s)   /* [277] FUN_8c026270  activate_spline_instance */
{
    /* DC: pops 2 ints, forwards them to `FUN_8c0dafb0`, then sets the
     * activate flag (field 0) of the DAT_8c151ddc record created by
     * API[276] to 1. Ground-truthed via FUN_8c026270. Same "real code,
     * zero real script callers" situation as API[276] above (relabeled
     * to match) -- pop the 2 ints to keep the stack balanced without
     * inventing the record/flag state. */
    asb_pop_int(s);
    asb_pop_int(s);
}

static void api_278(asb_script_t *s)   /* [278] FUN_8c0262ac  deactivate_spline_instance */
{
    /* DC: no args, no return — sets the DAT_8c151ddc record's activate flag
     * to 0 (the API[277] counterpart). Ground-truthed via FUN_8c0262ac.
     * Correct no-op shape already (nothing to pop/push); relabeled to match
     * API[276]/[277]'s corrected "Spline instance," not generic "script
     * instance" (see API[276]'s comment for the full correction). */
    (void)s;
}

static void api_279(asb_script_t *s)   /* [279] FUN_8c0269c8  set_current_ui_object */
{
    /* DC: pops 1 int, stores it into a "current object" global
     * (_DAT_8c18af24) — the first of a small "select a target, then act
     * on it" cluster with API[280]/[281] below. Ground-truthed via
     * FUN_8c0269c8 (todo.md's "Block 2 deep pass, batch 12" find). That
     * global isn't modeled on this port, so pop the value to keep the
     * stack balanced (previous stub popped nothing — same bug class as
     * API[397] etc.). */
    asb_pop_int(s);
}

static void api_280(asb_script_t *s)   /* [280] mark_current_ui_object (tentative) — FUN_8c0269e8 -> FUN_8c0c34f4 */
{
    /* DC: takes no VM operand — acts on the `API[279]`/
     * `set_current_ui_object` "current object" global (`_DAT_8c18af24`)
     * via `FUN_8c0c34f4` — the confirmed upsert into the UI-object-
     * marker registry (`API[207]`'s target), registering/updating the
     * *currently selected* object as a marker using its own field data
     * as the record contents. Ground-truthed via FUN_8c0269e8 ->
     * FUN_8c0c34f4. Correct empty shape already. */
    (void)s;
}

static void api_281(asb_script_t *s)   /* [281] unmark_current_ui_object (tentative) — FUN_8c026a3c -> FUN_8c0c3624 */
{
    /* DC: takes no VM operand — forwards the `API[279]` "current object"
     * global and the calling script's own pointer into `FUN_8c0c3624` —
     * the confirmed remove-by-key call (`API[208]`'s target) — removing
     * the currently-selected object's marker from the same registry.
     * Ground-truthed via FUN_8c026a3c -> FUN_8c0c3624. Correct empty
     * shape already. */
    (void)s;
}

static void api_282(asb_script_t *s)   /* [282] FUN_8c0262c4  register_font(name, cols, rows, cell_w, cell_h, charset, flags) -- was "draw_formatted_text" */
{
    /* CORRECTED + IMPLEMENTED 2026-07-31. It does not draw anything: it
     * DECLARES a font. The old comment already had the decisive fact in
     * it -- "FUN_8c0e79ba [...] looks up a font resource by name" -- and
     * this project's own font work had gone further still, identifying
     * FUN_8c0e79ba as *the DC font loader* that src/font2d.c mirrors
     * (see font2d.c's header: the ink-bbox advance derivation is taken
     * from it). The answer was already in the repository; only the
     * dispatch-table label was guessed.
     *
     * Argument order, straight from the wrapper's forwarding -- it pops
     * (int, ref, int, int, int, int, ref) and calls
     * FUN_8c0e79ba(uVar8, uVar7, uVar6, uVar5, uVar4, uVar3, cVar2),
     * so scripts push:
     *
     *     name, cols, rows, cell_w, cell_h, charset, flags
     *
     * The corpus confirms every field independently. HEADHUNTER.ASB
     * registers all eleven shipped fonts; e.g.
     *
     *     'Font_Options_Big', 7, 9, 35, 28, "ABCDEFGHIJ...", 2
     *     'Font_Estile',     12, 11, 21, 20, "1234567890,...", 3
     *
     * and font2d.c's own atlas analysis -- which derives the grid
     * empirically, with no knowledge of these numbers -- measures
     * "cell 35x28, 7 cols" and "cell 21x20, 12 cols" respectively. Two
     * independent derivations agreeing on all four values. The cell
     * counts also bracket the charsets correctly (7*9=63 cells for 62
     * characters, 12*11=132 for 121).
     *
     * `flags` (3 / 2 / 0 across the corpus) is not identified. Not
     * claimed.
     *
     * **Implemented** via font2d_register_charset(). For the eleven
     * fonts in HEADHUNTER.ASB this is redundant by construction --
     * font2d.c's built-in table was generated from these very
     * registrations (todo.md entry 28). The reason to wire it anyway is
     * the fonts that are NOT declared there: LICENCE_A01.ASB registers
     * its own "font_terminator" with charset "1234567890:/", and no
     * generated table can ever cover a level-local font. The grid ints
     * are deliberately NOT forwarded -- font2d derives them itself and
     * was just shown to get them right, so overriding a working
     * derivation with a second source of truth would only add a way for
     * the two to disagree.
     *
     * Ground-truthed via FUN_8c0262c4 + the corpus registrations.
     * Original partial trace kept below for the FUN_8c0e79ba detail:
     *
     * Partially completing a trace left "untraced": FUN_8c0e79ba is a
     * large (~250+ line, 8KB+ local stack buffer) function that looks up
     * a font resource by name in a "Fonts_" directory (via
     * FUN_8c0c292c(s_Fonts_, name_buf)) and formats an input string
     * (built via the sprintf-like FUN_8c1247d4, same helper the puzzle-
     * launcher family uses for widget names) into what is almost
     * certainly a glyph-layout/text-rendering buffer -- too large to
     * fully read this session, but the shape (font lookup + string
     * format + huge scratch buffer) strongly suggests a text-drawing or
     * text-measurement routine, not confirmed to the same standard as
     * this session's other renames -- hence "(tentative)". Pop shape (1
     * int + 1 ref + 4 ints + 1 ref, 7 total) re-counted via this
     * session's automated pop/push audit (tools/pop_push_audit.py); the
     * original 6-pop implementation undercounted the middle int group by
     * one. Ground-truthed via FUN_8c0262c4/FUN_8c0e79ba (partial). No
     * font/text system exists on this port, so pop the correct shape to
     * keep the stack balanced; behavior not implemented. */
    asb_pop_int(s);                       /* flags  (unidentified) */
    const char *charset = asb_pop_str(s);
    asb_pop_int(s);                       /* cell_h -- font2d derives its own */
    asb_pop_int(s);                       /* cell_w */
    asb_pop_int(s);                       /* rows   */
    asb_pop_int(s);                       /* cols   */
    const char *name = asb_pop_str(s);

    font2d_register_charset(name, charset);
}

static void api_283(asb_script_t *s)   /* [283] FUN_8c026358  clear_checkpoint_bank (tentative) */
{
    /* DC: takes no VM operand — forwards the calling script's own
     * pointer into FUN_8c0e8414 — now traced: zeroes the "active" flag
     * of all 8 slots in the current room-bank's checkpoint/marker table
     * (`DAT_8c151e68 * 0x2e00 + slot*0xb8`) — the EXACT same table
     * `API[287]`/`API[288]`'s `FUN_8c0e9e74` registration function
     * (this session's own bike-race checkpoint finding) allocates into.
     * Reads as a "clear all checkpoints for this bank" reset call,
     * plausibly run at the start of a licence-test attempt. Ground-
     * truthed via FUN_8c026358/FUN_8c0e8414 (cross-referenced against
     * `API[287]`'s own writeup). Correct empty shape already. */
    (void)s;
}

static void api_284(asb_script_t *s)   /* [284] FUN_8c026370  draw_text_immediate(font, color/params, x, y, text) (tentative) */
{
    /* DC: pops 2 refs + 3 ints, forwards to FUN_8c0e8460 — now fully
     * traced: this IS the confirmed font-draw entry point
     * `project_font_system.md`'s memory already names by address
     * (`FUN_8c0e8460`/`FUN_8c0e9168`, alongside the already-confirmed
     * `FUN_8c0e99c0` font-resource resolver this function calls first).
     * Walks the popped text string character-by-character, handling
     * newline/space specially, reading per-glyph advance/kerning from
     * the resolved font resource, and calls a function pointer
     * (`_DAT_8c189a3c`, the shared glyph-quad-draw callback) per
     * character with computed screen-space quad coordinates — a real,
     * *immediate* (draw-now, not widget-based) text-rendering call,
     * distinct from the `FUN_8c09934a`-based persistent HUD-widget
     * system this project has more extensively documented elsewhere.
     * `API[285]`/`[286]` below are numeric-formatting variants of the
     * exact same draw call. Ground-truthed via FUN_8c026370/
     * FUN_8c0e8460/FUN_8c0e99c0. No such immediate text-draw system
     * exists on this port, so pop the correct shape (previous stub
     * already did this correctly — label-only fix). */
    asb_pop_ref(s);
    asb_pop_int(s); asb_pop_int(s); asb_pop_int(s);
    asb_pop_ref(s);
}

static void api_285(asb_script_t *s)   /* [285] FUN_8c026430  draw_number_immediate_a(font, x, y, color, value) (tentative) */
{
    /* DC: pops 4 ints + 1 ref, forwards to FUN_8c0e9a1c — now traced:
     * `sprintf`-formats the popped numeric value through a template
     * string (`&DAT_8c13fa68`) into a stack buffer, then calls the SAME
     * confirmed immediate text-draw entry point as `API[284]` above
     * (`FUN_8c0e8460`) with the formatted string. A "draw this number
     * as text" convenience wrapper. Ground-truthed via FUN_8c026430/
     * FUN_8c0e9a1c/FUN_8c0e8460. No such system exists on this port, so
     * pop the correct shape (previous stub already did this correctly
     * — label-only fix). */
    asb_pop_int(s); asb_pop_int(s); asb_pop_int(s); asb_pop_int(s);
    asb_pop_ref(s);
}

static void api_286(asb_script_t *s)   /* [286] FUN_8c026510  draw_number_immediate_b(font, x, y, color, value) (tentative) */
{
    /* DC: pops 1 float + 3 ints + 1 ref, forwards to FUN_8c0e9a64 — the
     * byte-identical sibling of `API[285]` above: `sprintf`-formats the
     * value through a DIFFERENT template (`&DAT_8c13fa6c`, vs. `285`'s
     * `&DAT_8c13fa68` — plausibly a different digit-count/decimal-place
     * format) and forwards to the same confirmed `FUN_8c0e8460`
     * immediate text-draw entry point `API[284]` uses. Ground-truthed
     * via FUN_8c026510/FUN_8c0e9a64/FUN_8c0e8460 (todo.md's "Block 2
     * deep pass, batch 13" low-signal cluster, now fully resolved). Pop
     * the correct shape (previous stub already did this correctly —
     * label-only fix). */
    asb_pop_float(s);
    asb_pop_int(s); asb_pop_int(s); asb_pop_int(s);
    asb_pop_ref(s);
}

static void api_287(asb_script_t *s)   /* [287] FUN_8c0263c8  create_screen_text(font, x, y, colour, frames, text) -- was "register_race_checkpoint" */
{
    /* CORRECTED 2026-07-31. Not a checkpoint registry: this is the
     * game's **on-screen text stack**. `CHECKPOINT` and
     * `MISSED CHECKPOINTS!` are the strings being *displayed*, not the
     * names of anything being registered -- which is also why one of
     * them is a sentence ending in an exclamation mark.
     *
     * The ROM names the system itself. `FUN_8c0ea65a` pushes a stack
     * level and panics with the verbatim literal
     * **"Text stack overflow, increase st..."** (`0x8c13fa70`).
     *
     * Argument order, from FUN_8c0263c8's pops forwarded as
     * FUN_8c0e9e74(ref2, i4, i3, i2, i1, ref1, 0) -- scripts push
     * `font, x, y, colour, frames, text`. Record layout (stride 0xb8),
     * in a **4-bank x 64-slot** table at 0x8c2d42dc, bank index
     * `DAT_8c151e68`, bank stride 0x2e00 (= 64 * 0xb8 exactly):
     *
     *     +0x00  active flag (1 = slot in use)
     *     +0x04  x                     80 / 170 in the corpus
     *     +0x08  y                     230
     *     +0x0c  colour (ARGB)         -1 at both sites
     *     +0x10  lifetime in FRAMES    60
     *     +0x14  font name  (0x20 b)   'FONT_OPTIONS_BIG'
     *     +0x34  text       (0x80 b)   'CHECKPOINT' / 'MISSED CHECKPOINTS!'
     *     +0xb4  renderer selector     always 0 from this API
     *
     * None of that rests on inference from the two script sites alone:
     * FUN_8c0e9e74 has **ten other callers inside the ROM**, all passing
     * the same shape with literals that name every field. E.g.
     * FUN_8c04fb24:
     *
     *     FUN_8c0e9e74("DebugFont", 0x28, 200, 0xffffffff, 0x1e,
     *                  "ITEM_ADDED", 0);
     *
     * -- a font name, x, y, **0xffffffff** (white, at every one of the
     * ten sites, which is what settles `+0x0c` as a colour rather than
     * some attribute word), **0x1e = 30 frames** for a pickup toast, and
     * a displayed message string exactly parallel to
     * 'MISSED CHECKPOINTS!'. The engine uses its own text stack for
     * debug and HUD messages through the same entry point.
     *
     * `+0x10` is the field the old writeup guessed at ("plausibly
     * position/radius/order"). The per-frame drawer `FUN_8c0e9fe0`
     * settles it: for every active slot it draws
     * `(font, x, y, colour, text)` via `FUN_8c0e8460` (or `FUN_8c0e9168`
     * when `+0xb4` is non-zero), then **decrements `+0x10` and clears
     * the active flag when it reaches 0**. So it is a countdown, and 60
     * frames is exactly the right dwell for a transient "MISSED
     * CHECKPOINTS!" banner. A value <= 0 never expires.
     *
     * Stack discipline: `FUN_8c0ea6fc` resets all 4 banks,
     * `FUN_8c0ea65a` pushes a level (max index 3). Both clear only the
     * **first 8** slots of a bank while the allocator and the drawer
     * both walk all **64** -- an inconsistency in the original game, not
     * a transcription error here. Harmless in practice because the
     * frame countdown frees slots anyway.
     *
     * Corpus: 8 sites, all in the bike-licence scripts
     * (LICENCE_A01/AA01/B01/C01), 2 per script, identical arguments
     * apart from x. So the connection to
     * [[project_bike_race_checkpoints]] is real, but incidental -- those
     * scripts are simply the only ones that put text on screen this way.
     *
     * **IMPLEMENTED** (2026-07-31) via `ui_text_push_screen_text()`:
     * `src/font2d.c` already renders the game's own PVR atlases and
     * `src/ui_text.c` already owns a per-frame overlay hook, so the
     * whole record -- font, position, colour, frame countdown, string --
     * maps onto machinery that existed. The port keeps the 64 slots but
     * not the DC's 4 banks: nothing reachable here pushes a bank level.
     *
     * One prerequisite had to be fixed first. `FONT_OPTIONS_BIG` was not
     * in font2d.c's charset table and fell back to FONT_ESTILE's order,
     * which puts 'A' at slot 29 -- but FONT_OPTIONS_BIG is an all-caps
     * atlas with 'A' at slot **0**, so every letter would have been
     * wrong by 29 cells. The real charsets turned out to be in the game's
     * own data all along: `HEADHUNTER.ASB` registers all eleven shipped
     * fonts through `API[282]`, charset string included. font2d.c's table
     * is now generated from those registrations. See todo.md entry 28.
     *
     * Ground-truthed via FUN_8c0263c8/FUN_8c0e9e74/FUN_8c0e9fe0/
     * FUN_8c0e8460/FUN_8c0ea65a/FUN_8c0ea6fc. Original trace, kept for
     * the allocator detail:
     *
     * DC: pops 2 refs + 4 ints, forwards to `FUN_8c0e9e74` — now
     * traced: a slot allocator over a per-level-bank table (bank index
     * `DAT_8c151e68`, 64 slots/bank, 0xb8-byte stride), which on the
     * first free slot sets an active flag, stores the 4 int fields at
     * `+4/+8/+0xc/+0x10`, a constant `0` at `+0xb4`, and `strcpy`s
     * (`FUN_8c1247d4`) the 2 name/label ref arguments into `+0x14` and
     * `+0x34`. 8 real
     * corpus call sites, exclusively `LICENCE_A01`/`LICENCE_AA01`
     * (bike-race licence-test scripts — see `[[project_bike_race_checkpoints]]`,
     * which already ground-truthed the `CHECKPOINTS` HUD chain
     * `API[486]`/`[490]`/`[491]`/`[492]`). This looks like a *different*,
     * earlier step in that same minigame: registering a named
     * checkpoint/marker record (plausibly name + 4 numeric fields, e.g.
     * position/radius/order) that the confirmed HUD chain later reads
     * by index. Not yet cross-checked against that chain's own table,
     * so the exact field semantics are inference, not confirmed.
     * Ground-truthed via FUN_8c0263c8/FUN_8c0e9e74. No such registry
     * exists on this port, so pop the correct shape (previous stub
     * already did this correctly — label-only fix). */
    const char *text = asb_pop_str(s);              /* -> +0x34 */
    int frames       = asb_pop_int(s);              /* -> +0x10 */
    int colour       = asb_pop_int(s);              /* -> +0x0c */
    int y            = asb_pop_int(s);              /* -> +0x08 */
    int x            = asb_pop_int(s);              /* -> +0x04 */
    const char *font = asb_pop_str(s);              /* -> +0x14 */

    /* Same lazy bring-up the other text APIs use -- the overlay hook and the
     * font atlases are only loaded once something actually asks for text. */
    asb_ensure_ui_text();
    ui_text_push_screen_text(font, x, y, (unsigned int)colour, frames, text);
}

static void api_288(asb_script_t *s)   /* [288] FUN_8c026488  register_numbered_ui_label(x, y, type, flag, id, label) -- was mislabeled "register_race_checkpoint_numbered" */
{
    /* DC: pops 5 ints + 1 ref, formats the first int into a string
     * buffer via FUN_8c124748 (likely `sprintf`-style int-to-string, a
     * generated numeric name/label), then forwards into the SAME
     * `FUN_8c0e9e74` 64-slot record allocator as `API[287]` above (see
     * its comment for the full field-layout trail) — using the
     * generated numeric string as the record's primary name field
     * instead of a literal ref string.
     *
     * 2026-07-24 correction: the "race checkpoint" framing (assumed by
     * analogy with API[287], which shares the same underlying
     * allocator) does not hold for this specific entry point. Corpus-
     * wide, `API[288]` has exactly **1 real call site total, in
     * `5060HZ.ASB`** (this project's confirmed display/refresh-rate
     * settings screen, `todo.md`'s "MAINMENU table" follow-up) — zero
     * race-script callers at all, unlike `API[287]`'s 8 calls across
     * 4 `LICENCE_*` scripts. Read that one real call site's own pushed
     * args: `(ref="no_choice_..." label, x=303, y=360, flags=-1, 1,
     * counter)` — `303`/`360` are plausible screen-pixel coordinates
     * (well within NTSC 640x480), not a race-track position/radius —
     * consistent with this being a generic **numbered UI text-label
     * registration** (e.g. labeling one of the "50Hz"/"60Hz"/"Test"
     * menu options with an index), not anything race-specific. The
     * shared `FUN_8c0e9e74` allocator itself is confirmed generic (used
     * by both a race-checkpoint registrar and this unrelated menu
     * screen) — `API[287]`'s own "race checkpoint" label stays correct
     * for its own real usage, but this sibling was over-narrowly
     * inferred by analogy rather than checked against its own real
     * caller. Ground-truthed via FUN_8c026488/FUN_8c0e9e74. No such
     * registry exists on this port, so pop the correct shape (previous
     * stub already did this correctly — label-only fix). */
    asb_pop_int(s); asb_pop_int(s); asb_pop_int(s); asb_pop_int(s); asb_pop_int(s);
    asb_pop_ref(s);
}

static void api_289(asb_script_t *s)   /* [289] init_ingame_menu(full_init) — FUN_8c026568 -> FUN_8c083bcc */
{
    /* DC: pops 1 int, forwards it to FUN_8c083bcc — a 972-line function
     * that builds the entire in-game Pause Menu widget set: 4 tabs
     * (`IngameMenu_`-prefixed `DATA`/`ITEM`/`MAP`/`STAT` frames, e.g.
     * `TOP_text_data`/`_item`/`_map`/`_stat` + their `_hi` highlighted
     * variants), the equipped-weapon display (`EquippedWeapon`), the
     * license/mission-completion STAT page for both playable characters
     * (`STAT_license`/`STAT_license_angela` — ties to the already-
     * confirmed License/mission-log system and the Jack/Angela dual-
     * inventory finding), and a `savegame_frame`/`savegame_select`/
     * `savegame_bottom` sub-screen — the exact same save-game UI whose
     * runtime logic (`FUN_8c0866a4`) was traced earlier this session.
     * This resolves `todo.md`'s previously-untouched "Pause menu" row:
     * the pause menu is a real, 4-tab (Data/Item/Map/Stat) interface,
     * of which the save screen is one piece. **Corpus-confirmed**:
     * called 113 times across the AHF corpus, once per level's main
     * script at startup, with a literal `0` or `1` argument (`1` on
     * each license-chapter's first level, `0` on its sequels) —
     * consistent with "full init" vs. "already initialized, lightweight
     * refresh". Ground-truthed via FUN_8c026568 -> FUN_8c083bcc. Not
     * implemented (no pause-menu UI framework exists on this port —
     * same blocker as the puzzle-minigame family). Pop the value
     * (previous stub already did — correct shape, label/comment-only
     * fix). */
    asb_pop_int(s);
}

static void api_290(asb_script_t *s)   /* [290] FUN_8c026734  spawn_minimap_icon */
{
    /* DC: pops 4 ints + 1 ref, forwards them to FUN_8c08aad0 — the
     * minimap icon-spawning system: spawns a named IngameMenu_ widget by
     * the ref's resource name, then also spawns MapIndicatorJack
     * (Jack's own minimap position marker) if that succeeds. Ground-
     * truthed via FUN_8c026734 (todo.md's "Block 2 deep pass, batch 8"
     * find). No HUD/minimap system exists on this port, so pop the 5
     * values to keep the stack balanced (previous stub popped nothing —
     * same bug class as API[397] etc.). */
    asb_pop_int(s); asb_pop_int(s); asb_pop_int(s); asb_pop_int(s);
    asb_pop_ref(s);
}

static void api_291(asb_script_t *s)   /* [291] reset_object_slot_table (tentative) — FUN_8c02678c -> FUN_8c08c47c */
{
    /* DC: takes no VM operand — forwards the calling script's own pointer
     * into FUN_8c08c47c, which zeroes 4 scalar globals plus a 20-entry
     * object-pointer table (`-0x73dba08c`-based) — the same table
     * `FUN_8c08cb24`/`60`/`bd4` (untraced siblings, no confirmed
     * `CALL_API` wrapper found for them yet) index to look up a sub-
     * object and toggle a per-item byte marker (`0xfe`/`0`) alongside a
     * generic-bitfield-array flag (via the confirmed `FUN_8c070f98`).
     * Exact game-content meaning of the 20 slots not confirmed by any
     * string this pass — reads structurally as an init/reset for a
     * small per-level object-reference table, hence "tentative". No
     * return value. Ground-truthed via FUN_8c02678c -> FUN_8c08c47c. No
     * such table exists on this port, so this stays a no-op. Correct
     * empty shape already. */
    (void)s;
}

static void api_292(asb_script_t *s)   /* [292] FUN_8c0267a4  create_or_get_radar_map_instance -- confirmed: all args are map ASSET names */
{
    /* DC: pops (color_or_type_tag, owner_id, map_name_ref), forwards to
     * FUN_8c08c52c -- a real, previously-undocumented in-game **radar/
     * map screen** system (own recovered string evidence:
     * `"IngameMenu"`/`"MapTargetTriggerDevice"`/`"MapTargetPrimary"`/
     * `"MapTargetReference"`/`"MapTargetJack"`/`"MapOriginJack"` widget
     * names, all built via the confirmed generic 2D-widget constructor
     * `FUN_8c09934a` -- this is a real HUD "blip" system for Jack's
     * position, target/reference points, and trigger devices on a map,
     * matching a much older unconfirmed lead in this doc, "a radar_jack
     * function (player radar blip)"). Resolves a `Maps\<name>` widget
     * resource for the given map name, finds-or-creates a tracked
     * instance in a `DAT_8c14d78c`-counted pool keyed by `owner_id`
     * (linear scan, matching the same idiom as other resource pools
     * this project has documented), stores the type/color tag, and
     * returns the pool index. **185 real corpus call sites across 66
     * scripts** -- real, actively-used machinery. Exact per-argument
     * roles for `owner_id`/the type tag not individually confirmed.
     * Ground-truthed via FUN_8c0267a4/FUN_8c08c52c. No radar/map HUD
     * exists on this port, so pop shape was already correct (label-
     * only fix). See API[293]/[297] below for 2 more members of this
     * same cluster. */
    asb_pop_int(s); asb_pop_int(s); asb_pop_ref(s); asb_push_ref(s, NULL);
    /* **Confirmed 2026-07-31 (todo.md entry 24)**, "(tentative)"
     * dropped: `tools/api_string_args.py` resolves 165 name arguments
     * across the corpus and every one is a map ASSET name --
     * FACTORYAREA_MAP (21), BEACH_AREA_MAP (21), FORTUNE_HILL (21),
     * BiotechOutdoorMap (21), F1_MAP, F2_MAP, B2_MAP -- matching the
     * `Maps\<name>` widget path documented above. API[297] at the same
     * 185 sites takes the human-readable label for the same region. */
}

static void api_293(asb_script_t *s)   /* [293] FUN_8c0267f0  set_radar_icon_state (tentative) */
{
    /* DC: pops (icon_index, map_index), forwards to FUN_8c08cb60 --
     * now traced (was "untraced" in an earlier pass): writes a state
     * byte `0xfe` into the same radar-map instance's `+0x1a4` icon-
     * state array API[292]'s FUN_8c08c52c above already establishes
     * (that array is initialized per-icon to `0x7f`/`0`/`0xfe`/`0xff`
     * depending on context in the creation path), then calls
     * FUN_8c070f98(map's owner_id, icon_index, 1) -- the same
     * "refresh/redraw this icon" call the creation path also uses.
     * Reads as "mark this map icon as highlighted/active" -- part of
     * the same radar/map HUD cluster as API[292]/[297]. **0 real
     * corpus call sites** -- present and correctly traced, but no
     * shipped script exercises it. Ground-truthed via FUN_8c0267f0/
     * FUN_8c08cb60. No radar/map HUD exists on this port; pop shape
     * was already correct (label-only fix). */
    asb_pop_int(s); asb_pop_int(s);
}

static void api_294(asb_script_t *s)   /* [294] FUN_8c026820  clear_map_target_slot(map_idx, target_idx) (tentative) */
{
    /* DC: pops 2 ints, forwards to FUN_8c08cbd4 — traced further: reads
     * a per-map-instance pointer from a 20-slot table (indexed by the
     * 1st popped value, reset in bulk by a sibling `FUN_8c08c47c`),
     * clears a byte at that instance's `+0x1a4` sub-array (indexed by
     * the 2nd popped value), then forwards to the confirmed per-level
     * flag-bank write primitive (`FUN_8c070f98`) to clear a matching
     * flag. Sits directly inside the confirmed pause-menu MAP-tab
     * cluster (`API[292]`/`[293]`/`[296]`/`[297]`, see
     * `project_pause_menu_map_tab` doc) both by CALL_API table position
     * and by table shape — plausibly "clear/hide one target icon on a
     * given map instance," the reset counterpart to `API[305]`/
     * `place_map_target_icon`. Not fully confirmed. Ground-truthed via
     * FUN_8c026820/FUN_8c08cbd4/FUN_8c08c47c. No such map-tab system
     * exists on this port, so pop the 2 values (previous stub already
     * did this correctly — label-only fix). */
    asb_pop_int(s); asb_pop_int(s);
}

static void api_296(asb_script_t *s)   /* [296] FUN_8c026850  set_active_radar_map (tentative) */
{
    /* DC: pops 1 int (map index) and forwards to FUN_8c08c4d0 --
     * confirmed via the identical globals (`DAT_8c14d78c`-counted
     * pool, base `-0x73dba08c`) as another entry point into the same
     * pause-menu `MAP`-tab cluster `API[292]`/`create_or_get_radar_
     * map_instance` and `API[297]`/`update_radar_icon_position` above
     * already ground-truthed. Bounds-checks the index against the
     * live instance count, then sets `DAT_8c14d790` (a "current active
     * map" index global) and caches 2 fields from the selected
     * instance into shortcut globals (`_DAT_8c245f68`/`_6c`) --
     * reads as "make this map instance the one currently displayed,"
     * the natural companion to `API[292]`'s create-or-get call. 68
     * real corpus call sites across 67 scripts. Ground-truthed via
     * FUN_8c026850/FUN_8c08c4d0; see API[292] above for the full MAP-
     * tab cluster writeup. No radar/map-tab UI exists on this port,
     * so pop shape was already correct (label-only fix). */
    asb_pop_int(s);
}

static void api_297(asb_script_t *s)   /* [297] FUN_8c026874  set_map_region_label(name, x5 floats, idx) -- the ref is a LABEL, not an icon id */
{
    /* int(0), float x5, ref — 7 args (context-verified; scanner unreliable here)
     *
     * DC: forwards to FUN_8c08cd08, which operates on the same
     * DAT_8c14d78c-counted radar-map instance pool API[292]/[293]
     * above already ground-truthed (identical base pointer,
     * -0x73dba08c). When the map-index argument is -1, it loops every
     * registered map instance, but only touches ones whose current
     * game mode (FUN_8c073980) reads 6 -- plausibly "the radar/map
     * screen is the active UI mode" -- and writes the 5 popped floats
     * into per-icon position fields (struct offsets +8/+0x1c, the same
     * icon-array shape API[292]'s creation path already establishes).
     * Reads as "update a map icon's on-screen position" -- e.g. Jack's
     * live blip tracking his world position onto the map widget each
     * frame while the map is open. **185 real corpus call sites across
     * 66 scripts** -- exactly matching API[292]'s own usage count,
     * strongly suggesting most maps that get created also get their
     * icon position updated at least once (a natural create+position
     * pairing). Ground-truthed via FUN_8c026874/FUN_8c08cd08. No
     * radar/map HUD exists on this port; pop shape was already correct
     * (label-only fix).
     *
     * **Two corrections 2026-07-31 (todo.md entry 24)**, both from
     * `tools/api_string_args.py`:
     *
     * 1. **The ref is a human-readable REGION LABEL, not an icon id.**
     *    All 167 resolved names are display names: `North District`
     *    (21), `South District` (21), `Fortune Hills` (21), `Biotech`
     *    (21), `F1` (21), `F2` (20), `B1` (10), `B2` (10). The matching
     *    API[292] at the same 185 sites / 66 scripts takes the map
     *    *asset* name instead (`FACTORYAREA_MAP`, `BEACH_AREA_MAP`,
     *    `F1_MAP`, `B2_MAP`), so the pair is "load this map asset" plus
     *    "label this region of it, at these coordinates". Districts are
     *    the outdoor city areas; F1..F4 / B1..B3 are building floors.
     * 2. **The mode-6 gate does NOT mean "the map screen is open".**
     *    That was guessed before the mode space was named. Mode 6 is
     *    the MOTORBIKE/outdoor mode (see API[224]/API[242]), so the
     *    loop is restricted to bike levels -- which fits, since the
     *    district names above are exactly the outdoor riding areas.
     *    Third place the old mode-6 misreading had propagated to. */
    asb_pop_ref(s);
    asb_pop_float(s); asb_pop_float(s); asb_pop_float(s);
    asb_pop_float(s); asb_pop_float(s);
    asb_pop_int(s);
}

static void api_298(asb_script_t *s)   /* [298] FUN_8c0268f0  set_map_flag_from_instance(map_idx) (tentative) */
{
    /* DC: pops 1 int (map instance index into the same 20-slot table
     * `API[294]` above uses), forwards to FUN_8c08cb24 — reads a `u16`
     * field from the resolved map instance (`+4`, then `+6` of that)
     * and forwards it into the confirmed per-level flag-bank primitive
     * (`FUN_8c070f98`) with mode `1` (vs. `API[294]`'s mode `0`) — the
     * set-side counterpart. Same confirmed pause-menu MAP-tab cluster
     * context as `API[294]`. Ground-truthed via FUN_8c0268f0/
     * FUN_8c08cb24. No such map-tab system exists on this port, so pop
     * the value (previous stub already did this correctly — label-only
     * fix). */
    asb_pop_int(s);
}

static void api_299(asb_script_t *s)   /* [299] FUN_8c026584  trigger_transition */
{
    /* DC: takes no VM operand at all — forwards the calling script's own
     * pointer into an untraced FUN_8c073980, stores the result in a
     * global (_DAT_8c20cd48), then calls FUN_8c073870(2)/FUN_8c08a434()
     * as pure side effects. Ground-truthed via FUN_8c026584. No
     * FUN_8c0dc150/162/178 pop call appears anywhere in this body, so
     * despite todo.md's "stores a popped value" paraphrase, there's
     * genuinely nothing on the VM stack to consume here — correct empty
     * shape already. The "trigger_transition" label itself is still
     * unconfirmed (per todo.md), left as-is. */
    (void)s;
}

static void api_300(asb_script_t *s)   /* [300] reset_ingame_ui_state (tentative) — FUN_8c0265c4 -> FUN_8c08cfe0 (now traced) */
{
    /* DC: takes no VM operand — forwards into FUN_8c08cfe0 (previously
     * untraced), a 6-statement reset: `FUN_8c08d164(0)`/`(1)` frees map-
     * marker slots 0/1 of the confirmed radar/map-instance table
     * (`0x8c245c68`, `API[292]`'s own pool); `DAT_8c14b738=0` +
     * `FUN_8c0d7918(0)` are the exact 2 statements found verbatim inside
     * the confirmed pause-menu CLOSE routine (`FUN_8c08a948`) -- forcibly
     * clears the pause-menu-open flag and resets the sound-emitter
     * pool's tick counter (`_DAT_8c2ce854`) to 0, just like closing the
     * menu; `_DAT_8c245f70=1` is the exact one-shot "recompute STAT-page
     * cache" flag read inside the pause menu's STAT tab (`FUN_8c0866a4`);
     * `DAT_8c151490=0` clears the confirmed pending toast/flash-message
     * flag (paired with `FUN_8c071340`, the "filofax"/PDA notification).
     * Reads as a general "force the in-game HUD/pause-menu overlay back
     * to a clean state" call -- 16 real corpus call sites across 9
     * scripts, e.g. S22_GS_AS.ASB, consistent with a level/cutscene-entry
     * cleanup. Ground-truthed via FUN_8c0265c4/FUN_8c08cfe0/
     * FUN_8c08d164/FUN_8c08a948/FUN_8c0866a4. Correct empty shape
     * already (label-only fix). */
    (void)s;
}

static void api_301(asb_script_t *s)   /* [301] unlock_database_document(doc_id) — FUN_8c0265dc -> FUN_8c11b82c(id,1)/FUN_8c0835e8(id,1) */
{
    /* CORRECTED 2026-08-10 — the "waypoint node" reading below was wrong,
     * and it was wrong in a way this codebase had already flagged without
     * placing: the old comment noted "the node count (59) doesn't exactly
     * match that system's per-race cap (16)". 59 was not a near-miss
     * against the race checkpoints. It is the size of the **in-game
     * document database** table at `0x8c154720` (60 records, stride 20,
     * `File_*.txt` + `DBF_*.txt`), already fully documented in
     * docs/formats.md. `FUN_8c11b82c` writes *that* table, so this API
     * means "the player has found document `doc_id`", not "waypoint N is
     * active". See docs/formats.md's "The offset base is +0x1e" section.
     *
     * `FUN_8c11b82c` reaches the table via `&DAT_8c15473e` =
     * `0x8c154720 + 0x1e`, which is **record 1's flags word** — so an
     * argument `n` addresses **record `n+1`**, and the `< 0x3b` bound
     * covers records 1..59. Flags: bit 0 = section separator (static),
     * bit 1 = unlocked (mirrored to persistent bit-bank `0x87` via
     * `FUN_8c070f98`), bit 2 = visible in the rendered list, bit 3 =
     * selection cursor. The two loops are not neighbour relinking: they
     * walk back to the enclosing section header (stop on bit 0, mark it
     * `| 0xc`) and forward to the next one, setting bit 2 on already-
     * unlocked siblings — i.e. a heading shows only once something under
     * it is unlocked. `DAT_8c152634` is then the new document's **row
     * position** in that list and `DAT_8c152658` the screen's dirty flag,
     * which together scroll it into view.
     *
     * Evidence, three independent checks: (1) `API[595]`'s 58 call sites
     * are all in `LEILA_OFFICE.ASB` with arguments 1,2,3…58 unbroken — a
     * reveal-everything pass over the table; (2) this API's 8 sites match
     * their levels — `LEILA_OFFICE` unlocks 32-35 = exactly one category
     * group (`DBF_CaseNotes`/`Queen`/`Phoenix`/`Biotech`), `S27_HQ_3`
     * unlocks 3 = `File_CodeLockInfo.txt` and is the only level in the
     * corpus using the code-keypad APIs 473/474, the document's own text
     * describing that very puzzle; (3) all four callers of
     * `FUN_8c11b82c` are UI (these two APIs plus the two progression-tier
     * advancers), none in AI or pathfinding.
     *
     * `FUN_8c0835e8` remains as previously traced: sets a second bit-bank
     * flag (`0xc1`) for the same id, then fires the scene-transition-mode
     * dispatcher at mode 2 (`FUN_8c073870(2)`) — presumably the "new
     * document received" notification. `API[595]` is the general
     * enable/disable form.
     *
     * No database screen exists on this port, so pop the value to keep
     * the stack balanced. */
    asb_pop_int(s);
}

static void api_302(asb_script_t *s)   /* [302] FUN_8c026614 -> FUN_8c083658 */
{
    /* DC: unlock_record(index, reset_all) -- pops 2 ints (index popped
     * first/last-pushed, reset_all popped second) and forwards to
     * FUN_8c083658: if reset_all != 0, zeroes all 31 slots of a
     * condition-flag bank (category 0xc0, FUN_8c070f98) plus a parallel
     * 31-entry/0x14-byte-stride table (DAT_8c14d7b4) first; then always
     * sets flag [0xc0, index]=1 and DAT_8c14d7b4[index]=1, updates two
     * "current/active index" globals, and triggers what looks like an
     * on-screen unlock popup (FUN_8c082588, screen-rect-shaped args) plus
     * a jingle/sound cue (FUN_8c0d6a64) -- i.e. a real "achievement/
     * license-challenge #N unlocked" notification. 16 real `LICENCE_*`
     * level folders exist in this port's asset corpus (A01-04/AA01-04/
     * B01-04/C01-04) as a plausible subset of the 31-slot capacity (room
     * for non-license achievements too; not confirmed this table is
     * License-specific rather than a general achievement/unlock system).
     * Ground-truthed via FUN_8c026614 -> FUN_8c083658. Not implemented
     * (no achievement/notification system exists on this port); pop both
     * values only, matching the DC's own arg count (already correct). */
    asb_pop_int(s); asb_pop_int(s);
}

static void api_303(asb_script_t *s)   /* [303] FUN_8c026644 -> FUN_8c083772 */
{
    /* DC: clear_record(index) -- the write-side counterpart of API[302]
     * above: pops 1 int, forwards to FUN_8c083772, which clears flag
     * [0xc0, index] and zeroes DAT_8c14d7b4[index] (the same 31-slot
     * table API[302] sets) -- no popup/sound, a silent revoke.
     * Ground-truthed via FUN_8c026644 -> FUN_8c083772 (previously listed
     * here as "untraced"). Pop the value (previous stub popped nothing —
     * same bug class as API[397] etc.). */
    asb_pop_int(s);
}

static void api_304(asb_script_t *s)   /* [304] FUN_8c026668  update_lockon_reticle_position(target_idx, x, y) (tentative) */
{
    /* DC: pops 1 int + 2 floats, forwards to FUN_8c08345a — traced
     * further: saves the current game mode (`FUN_8c073980`) and
     * switches to mode `2` (via the confirmed `API[224]`/`set_game_mode`
     * primitive), then runs a perspective-divide-style computation
     * (position / distance) on a target selected from an array at
     * `param_3*4` to produce normalized screen-space X/Y (`_DAT_8c245f5c`/
     * `_DAT_8c245f60`); if the target matches the currently-tracked one
     * (`DAT_8c14d790`), also computes a delta against the previously-
     * stored screen position for that slot (`DAT_8c14d798`-indexed,
     * `0xc`-byte stride) — a smoothed reticle-movement delta. Finally
     * updates the "last target" index and clears a state flag
     * (`DAT_8c14b730=0`). Reads as a real lock-on/aim-assist reticle-
     * position updater, plausibly related to this project's already-
     * confirmed weapon lock-on mechanism (`project_weapon_use`
     * writeup). Ground-truthed via FUN_8c026668/FUN_8c08345a. No such
     * targeting-reticle system exists on this port, so pop the correct
     * shape (previous stub already did this correctly — label-only
     * fix). */
    asb_pop_int(s);
    asb_pop_float(s); asb_pop_float(s);
}

static void api_305(asb_script_t *s)   /* [305] FUN_8c026914  place_map_target_icon (tentative) */
{
    /* DC: pops (int, int, int, float, float), forwards to
     * FUN_8c08d020 -- confirmed part of the same pause-menu **`MAP`
     * tab** radar/map system `API[292]`/`create_or_get_radar_map_
     * instance` and `API[297]`/`update_radar_icon_position` above
     * already ground-truthed (identical globals: `0x8c245c68`, the
     * same buffer `FUN_8c08c52c` clears; `_DAT_8c245fd0`/`_fd4`/`_fd8`
     * -- the exact `MapTargetTriggerDevice`/`MapTargetPrimary`/
     * `MapTargetReference` widget handles that function builds).
     * Scans a `0x20`-byte-stride array (13 slots, indices `3`-`0xf`)
     * for one already at the given `(x,y)` float position or the
     * first inactive one, then dispatches to `FUN_8c08d114` with an
     * icon-type-selected widget handle (`param_4` picks between the
     * 3 `MapTarget*` handles, or a special case for `2`) and stores
     * the type selector into the claimed slot. Reads as "place/update
     * a map-target icon of a given type at a given map position" --
     * the icon-placement counterpart to `API[297]`'s per-map Jack-
     * blip position update. 109 real corpus call sites across 25
     * scripts. Ground-truthed via FUN_8c026914/FUN_8c08d020/
     * FUN_8c08d114. No radar/map-tab UI exists on this port, so pop
     * shape was already correct (label-only fix). */
    asb_pop_int(s);
    asb_pop_int(s);
    asb_pop_int(s);
    asb_pop_float(s);
    asb_pop_float(s);
}

static void api_306(asb_script_t *s)   /* [306] FUN_8c02696c  set_global_8c24440c (tentative, low confidence) */
{
    /* DC: pops 4 floats, forwards them (after an FUN_8c123e20 utility
     * call, called elsewhere in this file as a side-effect-only
     * primitive of still-unresolved purpose) to FUN_8c08b7c8 — now
     * traced: stores an 8-byte (double-width) value straight into a
     * single global (`_DAT_8c24440c`), no computation. Only 1 other
     * reader (`FUN_8c094e6c`) exists in the corpus, not examined this
     * pass — flagged low confidence on the field's actual meaning. 1
     * real corpus call site (`S27_HQ_1.ASB`). Ground-truthed via
     * FUN_8c02696c/FUN_8c08b7c8. Pop the 4 values (previous stub
     * already did this correctly — label-only fix). */
    asb_pop_float(s); asb_pop_float(s); asb_pop_float(s); asb_pop_float(s);
}

static void api_307(asb_script_t *s)   /* [307] FUN_8c026a5c  init_boss_defeated_banner (tentative) */
{
    /* DC: takes no VM operand — writes the same globals referenced by
     * FUN_8c0b4306's singular fixed-actor 3-stage death pipeline
     * ("boss defeated" banner/font-scroll system) from fixed constants,
     * then calls FUN_8c11256a(self)/FUN_8c08f13c()/FUN_8c073ef4() as
     * pure side effects. Ground-truthed via FUN_8c026a5c (todo.md's
     * "Block 2 deep pass, batch 15" find). That boss/credits-sequence
     * system isn't modeled on this port, so there's nothing to
     * trigger — correct empty shape already. */
    (void)s;
}

static void api_308(asb_script_t *s)   /* [308] FUN_8c026ac0  boss_actor_query(value) -> result (tentative) */
{
    /* DC: pops 1 int, forwards it to an untraced FUN_8c08fa5a (same
     * `0x8c08fxxx` boss-actor-adjacent cluster as API[307] above),
     * pushes 1 int result. Ground-truthed via FUN_8c026ac0. Pop the
     * value and push a 0 sentinel (previous stub did neither — same bug
     * class as API[397] etc.). */
    asb_pop_int(s);
    asb_push_int(s, 0);
}

static void api_309(asb_script_t *s)   /* [309] check_resource_limit(resource_id, amount) -> bool (tentative) — FUN_8c026af4 -> FUN_8c08f980 */
{
    /* DC: pops 2 ints (amount, resource_id — same order convention as
     * the confirmed siblings API[311]/[312]), forwards to FUN_8c08f980,
     * which linearly scans the confirmed general 256-entry resource-cap
     * table (`_DAT_8c246340`, the same table API[311]/`add_resource`,
     * API[312]/`consume_resource`, and API[313]/`get_resource_limit` all
     * operate on) for a matching id, returning `1` if `amount <=
     * entry.cap` (else `0`; also `0` if not found). Positionally sits
     * immediately before API[310]/`get_resource_starting_overflow` and
     * the rest of the resource-limit cluster (311-313, 319) in the
     * dispatch table — strong structural confirmation. Pushes 1 int
     * (bool), not a ref — the previous stub's `asb_push_ref(s, NULL)`
     * had no basis in the decompile (same class of bug as the
     * API[397]/[399] stack-shape fixes), corrected here. 18 real corpus
     * call sites across 12 scripts, e.g. `ANGELA_F1_AS.ASB`. Ground-
     * truthed via FUN_8c026af4/FUN_8c08f980; see API[311] above for the
     * shared table writeup.
     *
     * 2026-07-25: IMPLEMENTED. The DC returns `amount <= entry.cap`, and
     * `0` when the id is not in the table at all. Caps are not modelled
     * here (see API[313]), so an existing resource with no cap set answers
     * 1 -- "yes, that amount fits". Note this deliberately differs from the
     * DC for an ABSENT id, where the DC returns 0: keeping that would make
     * every first-time pickup fail, since nothing pre-populates the table
     * on this port the way the DC's ROM data does. */
    int amount = asb_pop_int(s);
    int res_id = asb_pop_int(s);
    const AsbResourceSlot *r = asb_res_find(res_id);
    if (r && r->cap != ASB_RES_NO_CAP) asb_push_int(s, amount <= r->cap ? 1 : 0);
    else                               asb_push_int(s, 1);
}

static void api_310(asb_script_t *s)   /* [310] get_resource_starting_overflow(resource_id) (tentative) — FUN_8c026b30 -> FUN_8c08f886 */
{
    /* DC: pops 1 int (resource_id), forwards it to FUN_8c08f886, which
     * calls FUN_8c08f758 — a difficulty-indexed (`FUN_8c093048`, the
     * confirmed difficulty getter) table of per-resource starting/
     * default amounts (e.g. resource `0x52` -> 100 on easy / 200 on
     * hard) — then looks up the resource's configured *cap* via the same
     * two-table system `API[313]`/`get_resource_limit` below queries
     * (a special 5-entry override table plus a general switchable
     * 256-entry table). If the cap is lower than the difficulty default,
     * returns the excess (`default - cap`); otherwise `0`. Reads as
     * **"how much does this resource's difficulty-based starting amount
     * exceed its configured cap"** — likely used to clamp initial
     * loadout, part of the confirmed resource/ammo-limit system
     * (`API[615]`'s "resource/ammo-count recalculation utility", now
     * fully resolved). Pushes 1 int result. Ground-truthed via
     * FUN_8c026b30 -> FUN_8c08f886 -> FUN_8c08f758/FUN_8c08fbe6. Pop the
     * value and push a 0 sentinel (previous stub did neither — same bug
     * class as API[397] etc.); no resource-inventory system exists on
     * this port. */
    asb_pop_int(s);
    asb_push_int(s, 0);
}

static void api_311(asb_script_t *s)   /* [311] add_resource(resource_id, amount) -> success — FUN_8c026b64 -> FUN_8c08f2dc */
{
    /* DC: pops 2 ints (amount, resource_id), forwards them to
     * FUN_8c08f2dc, which clamps `amount` against a per-resource-type
     * single-pickup cap (fixed for a few special IDs, e.g. `0x52`->30,
     * else the raw `amount`) and the confirmed "available headroom"
     * helper `API[310]`/`FUN_8c08f886`, then **adds** (`+=`, not
     * overwrite) the clamped amount into the matching slot of the same
     * two-table system `API[313]`/`get_resource_limit` reads from —
     * finding-or-creating a slot in the general 256-entry table, or
     * updating the 5-entry special table. This is the confirmed **grant/
     * pickup function** completing the resource/ammo-limit system
     * (`API[310]`/`[313]`/`[319]`/`[615]`). Pushes 1 int (success).
     * Ground-truthed via FUN_8c026b64 -> FUN_8c08f2dc -> FUN_8c08f886/
     * FUN_8c08fbe6. Pop the 2 values and push a 0 sentinel (previous
     * stub did neither — same bug class as API[397] etc.).
     *
     * 2026-07-25: IMPLEMENTED against this port's own resource table (see
     * the AsbResourceSlot block near the top of this file). The "no
     * resource-inventory system exists on this port" note is retracted.
     * The DC's single-pickup clamp is honoured only for the one case its
     * decompile actually names (id 0x52 -> 30); the general per-id clamp
     * table was not located, so other ids add their full amount. Pushes 1
     * on success, 0 if the table is full. */
    int amount = asb_pop_int(s);
    int res_id = asb_pop_int(s);

    if (res_id == 0x52 && amount > 30) amount = 30;

    AsbResourceSlot *r = asb_res_find_or_add(res_id);
    if (!r) { asb_push_int(s, 0); return; }
    r->amount += amount;
    if (r->cap != ASB_RES_NO_CAP && r->amount > r->cap) r->amount = r->cap;
    asb_push_int(s, 1);
}

static void api_312(asb_script_t *s)   /* [312] consume_resource(resource_id, amount) -> success (tentative) — FUN_8c026ba0 -> FUN_8c08f460 */
{
    /* DC: pops 2 ints (amount, resource_id — same pop order as the
     * confirmed sibling API[311]/add_resource), forwards to FUN_8c08f460,
     * the direct **removal counterpart** to API[311]'s grant/add: `-=`s
     * `amount` from the matching slot of the identical two-table system
     * (5-entry special table @ DAT_8c15229c / amount array @ 0x8c247344;
     * general 256-entry {id,amount} table @ _DAT_8c246340), deletes the
     * slot (id=0) if the result drops below 1, then runs a compaction
     * pass shifting later general-table entries down over any now-empty
     * slot so downstream linear scans stay dense. `amount == -1` acts as
     * a "wipe this resource type entirely" sentinel (unconditional
     * id=0). Pushes 1 int (success), not a ref — the previous stub's
     * `asb_push_ref(s, NULL)` had no basis in the decompile (same class
     * of bug as the API[397]/[399] stack-shape fixes), corrected here.
     * 22 real corpus call sites concentrated in LEILA_OFFICE_AS.ASB (VR
     * training level) — fits resetting/depleting simulated ammo between
     * training exercises. Ground-truthed via FUN_8c026ba0/FUN_8c08f460;
     * see API[311] above for the shared two-table system writeup.
     *
     * 2026-07-25: IMPLEMENTED. Reproduces all three real behaviours from
     * the decompile: `-=` the amount, delete the slot once it drops below
     * 1, and treat `amount == -1` as an unconditional "wipe this resource
     * type entirely" sentinel. Deletion goes through asb_res_erase(),
     * which compacts later entries down exactly like the DC's own pass.
     * Pushes 1 if the resource existed, 0 if there was nothing to take. */
    int amount = asb_pop_int(s);
    int res_id = asb_pop_int(s);

    AsbResourceSlot *r = asb_res_find(res_id);
    if (!r) { asb_push_int(s, 0); return; }

    if (amount == -1) { asb_res_erase(r); asb_push_int(s, 1); return; }

    r->amount -= amount;
    if (r->amount < 1) asb_res_erase(r);
    asb_push_int(s, 1);
}

static void api_313(asb_script_t *s)   /* [313] get_resource_limit(resource_id) -> max_amount — FUN_8c026bdc -> FUN_8c08f608 */
{
    /* DC: pops 1 int (resource_id), forwards it to FUN_8c08f608, which
     * checks a small 5-entry "special resource" table
     * (`FUN_8c08fbe6`/`&DAT_8c15229c`, `0x48` stride) first and, if the
     * ID isn't one of those, falls back to a general switchable 256-
     * entry table (`_DAT_8c246340`, `0x48`... 8-byte stride, toggled
     * between two fixed bases by `FUN_8c111f5e`'s `0`/`1` mode). This is
     * the exact function `API[615]`'s already-documented "resource/ammo-
     * count recalculation utility" (`FUN_8c103034`, todo.md's "Block 2
     * deep pass, batch 29" find) calls per-category as "threshold
     * lookups" — now confirmed as **the resource/ammo cap getter**,
     * completing that finding. Pushes the cap. Ground-truthed via
     * FUN_8c026bdc -> FUN_8c08f608 -> FUN_8c08fbe6.
     *
     * 2026-07-25: the table now exists here (see AsbResourceSlot), but the
     * CAP VALUE itself is still unknown -- which of each 0x48-byte entry's
     * fields holds it was never established, and the surrounding fields
     * decode as floats and packed flags. So this returns the slot's cap
     * only when one has actually been set, and 0 otherwise, rather than
     * inventing a limit. Callers that treat 0 as "no cap" therefore behave
     * as if resources are unlimited, which is the safe direction: it can
     * never wrongly refuse a pickup the player earned. */
    int res_id = asb_pop_int(s);
    const AsbResourceSlot *r = asb_res_find(res_id);
    asb_push_int(s, (r && r->cap != ASB_RES_NO_CAP) ? r->cap : 0);
}

static void api_314(asb_script_t *s)   /* [314] register_object_type_slot(slot, obj_ref) (tentative) — FUN_8c026c0c -> FUN_8c08faf0 */
{
    /* DC: pops 2 ints (obj_ref, slot), forwards them to FUN_8c08faf0,
     * which writes `obj_ref`'s type-id field (`*(obj_ref+4)`) into a
     * 101-entry, 0x80-byte-stride record table (`DAT_8c14db10`, offset
     * 0xc of each record) at index `slot` — same `0x8c08fxxx` boss-
     * defeated-banner/credits-sequence-adjacent cluster as `API[307]`/
     * `[308]`/`[316]`-`[318]` above. `API[315]`/`[326]` below are this
     * table's membership-test and bulk-reset counterparts. Exact
     * game-content meaning of the 101 slots (candidates: bosses/special
     * encounters already triggered, tracked to avoid re-firing) not
     * confirmed by any string found this pass, hence "tentative" — the
     * table structure itself is solid. No return value. Ground-truthed
     * via FUN_8c026c0c -> FUN_8c08faf0. Pop the 2 values (previous stub
     * popped nothing — same bug class as API[397] etc.). */
    asb_pop_int(s);
    asb_pop_int(s);
}

static void api_315(asb_script_t *s)   /* [315] is_object_type_registered(obj_ref) -> bool (tentative) — FUN_8c026c3c -> FUN_8c08fb0e */
{
    /* DC: pops 1 int (obj_ref), forwards it to FUN_8c08fb0e, which
     * scans the same 101-entry table `API[314]` writes into, checking
     * whether any slot's stored type-id matches `*(obj_ref+4)`. Pushes
     * the bool result. Ground-truthed via FUN_8c026c3c -> FUN_8c08fb0e
     * (todo.md's "Block 2 deep pass, batch 16" find, connected to
     * API[314]/[326] this session). Pop the value and push a 0 sentinel
     * (previous stub did neither — same bug class as API[397] etc.). */
    asb_pop_int(s);
    asb_push_int(s, 0);
}

static void api_316(asb_script_t *s)   /* [316] set_boss_sequence_flag(index) — FUN_8c026c70 -> FUN_8c08f1cc -> FUN_8c070f98 */
{
    /* DC: pops 1 int (index), forwards it to FUN_8c08f1cc, a thin call
     * into the confirmed generic bitfield array `FUN_8c070f98(bank,
     * index, set)` with a fixed bank of `0x80` and `set=1` — same
     * `0x8c08fxxx` boss-defeated-banner/credits-sequence-adjacent cluster
     * as API[307]/[308] above. `API[317]`/`[318]` below are this same
     * bank's clear/test counterparts. No return value. Ground-truthed
     * via FUN_8c026c70 -> FUN_8c08f1cc -> FUN_8c070f98. Pop the value
     * (previous stub popped nothing — same bug class as API[397] etc.);
     * that boss/credits-sequence system isn't modeled on this port. */
    asb_pop_int(s);
}

static void api_317(asb_script_t *s)   /* [317] clear_boss_sequence_flag(index) — FUN_8c026c98 -> FUN_8c08f1ee -> FUN_8c070f98 */
{
    /* DC: pops 1 int (index), forwards it to FUN_8c08f1ee — the exact
     * same `FUN_8c070f98(0x80, index, set)` call as API[316] above, but
     * with `set=0` — its clear counterpart. No return value.
     * Ground-truthed via FUN_8c026c98 -> FUN_8c08f1ee -> FUN_8c070f98.
     * Pop the value (previous stub popped nothing — same bug class as
     * API[397] etc.); that boss/credits-sequence system isn't modeled on
     * this port. */
    asb_pop_int(s);
}

static void api_318(asb_script_t *s)   /* [318] test_boss_sequence_flag(index) -> bool — FUN_8c026cc0 -> FUN_8c08f218 -> FUN_8c07100c */
{
    /* DC: pops 1 int (index), forwards it to FUN_8c08f218, a thin call
     * into the confirmed generic bitfield-array getter `FUN_8c07100c
     * (0x80, index)` — the read counterpart of `API[316]`/`[317]`'s
     * same fixed bank `0x80`, same `0x8c08fxxx` boss-defeated-banner/
     * credits-sequence-adjacent cluster. Pushes the bool result.
     * Ground-truthed via FUN_8c026cc0 -> FUN_8c08f218 -> FUN_8c07100c.
     * Pop the value and push a 0 sentinel (previous stub did neither —
     * same bug class as API[397] etc.); that boss/credits-sequence
     * system isn't modeled on this port. */
    asb_pop_int(s);
    asb_push_int(s, 0);
}

static void api_319(asb_script_t *s)   /* [319] select_resource_ui_row(resource_id) (tentative) — FUN_8c026cf4 -> FUN_8c08feb4 */
{
    /* DC: pops 1 int (resource_id), forwards it to FUN_8c08feb4. A
     * special `-1` clears the current selection (`FUN_8c1020b4
     * (0x8c2e1a14, 0)` — `0x8c2e1a14` is the confirmed shared UI/text-
     * rendering context already tied to the subtitle-rendering cluster).
     * Otherwise, after validating `resource_id` (`FUN_8c08fb5a`,
     * untraced), it finds the ID's slot in the confirmed switchable
     * 256-entry resource-limit table (`_DAT_8c246340`, same table
     * `API[313]`/`get_resource_limit` reads) and stores the slot+1 into
     * `DAT_8c150df8`; if the ID is *also* present in a separate 11-entry
     * table (`&DAT_8c152140`), it additionally calls `FUN_8c1020b4
     * (0x8c2e1a14, row_index)`. Reads as **"select/highlight a resource
     * in an inventory-style UI row list"**, tying the resource-limit
     * system to a display/selection UI. Discarded return value (the
     * wrapper never pushes it). Ground-truthed via FUN_8c026cf4 ->
     * FUN_8c08feb4. Pop the value (previous stub popped nothing — same
     * bug class as API[397] etc.); no such UI exists on this port. */
    asb_pop_int(s);
}

static void api_320(asb_script_t *s)   /* [320] FUN_8c026d7e  find_item_index_by_object_handle */
{
    /* IDENTIFIED 2026-08-20. This entry carried a placeholder name ("object_
     * check") and not one line of comment, which made it the single largest
     * undocumented handler in the table: 43 call sites across 39 scripts, five
     * times the next one. Ground truth is FUN_8c026d7e -> FUN_8c08ffba:
     *
     *     for (p = DAT_8c150dec; p < DAT_8c150df0; p += 0xc)
     *         if (arg == *(int *)(p + 8)) return (p - DAT_8c150dec) / 0xc;
     *     return -1;
     *
     * DAT_8c150dec/DAT_8c150df0 are the ITEM runtime table already ground-
     * truthed by API[225]/load_room_gamedata and reused by API[259]/[321]/
     * [614], and `+8` is the field FUN_8c0c0d4c's ITEM spawn loop stores each
     * placed item's live object into. So this is "given an item's spawned
     * object, which ITEM record is it?" -- the exact twin of API[344] for
     * doors, and the inverse direction of the AGD loader's own name -> object
     * spawn pass. The `__divls()` in the decompile is the SH-4 signed-division
     * helper computing the array index from the byte offset, which is why this
     * returns an *index* where API[344] returns a stored id field.
     *
     * IMPLEMENTED in the same pass: agd_item_spawn_all() now builds that table
     * and places the objects, so the lookup has something to match on. -1 for
     * "not an item", which is what the DC pushes too. */
    asb_push_int(s, agd_item_index_from_object(asb_pop_int(s)));
}

static void api_321(asb_script_t *s)   /* [321] FUN_8c026db4  get_item_flags(item_index) -> flags_word (tentative) */
{
    /* DC: pops 1 int (item index), forwards to FUN_8c08ff98, which
     * reads `*(item_index*0xc + DAT_8c150dec + 8)` — a whole 4-byte
     * word at offset +8 in a record of the confirmed `ITEM` runtime
     * table (`DAT_8c150dec`, 0xc-byte stride, ground-truthed via
     * `API[225]`/`load_room_gamedata`'s AGD-container writeup and
     * reused by `API[259]`/`API[614]` — the latter confirms `entry+8+3`
     * specifically is the visibility-toggle byte, meaning this call
     * reads that same byte *plus 3 sibling bytes* as one packed word),
     * then pushes the result (`FUN_8c0dc18a`). 12 real corpus call
     * sites, concentrated in `S22_GS.ASB`/`S22_GS_AS.ASB` (Gas Station
     * level). Ground-truthed via FUN_8c026db4/FUN_8c08ff98. No ITEM
     * table exists on this port, so pop the index and push a placeholder
     * (previous stub pushed a ref/pointer-typed NULL — corrected to an
     * int placeholder since the real field is a plain 4-byte word, not
     * a pointer; same bug class as API[309]/[312]).
     *
     * 2026-07-24 safety fix: `S27_HQ_3_AS.ASB` has a real call site
     * (instruction 1416) where this API's result feeds DIRECTLY into
     * `API[21]`/`hide_object` (instruction 1417, zero intervening
     * instructions) as the target handle -- regardless of whether the
     * real DC's packed flags word is really meant to double as an
     * object handle in that specific script, this port's placeholder
     * was `0`, and `API[21]` is now a real, implemented effect
     * (toggles `OBJ_FLAG_VISIBLE`). `asb_resolve_obj(0)` resolves to
     * whatever object occupies objman slot `0` (commonly Jack), so
     * this would have silently hidden the player instead of safely
     * no-op'ing. Changed to `-1`, already safely rejected by
     * `asb_resolve_obj()`'s `handle < 0` check -- matches this
     * codebase's established convention for this exact hazard
     * elsewhere (e.g. API[371]'s comment: "-1 prevents callers from
     * using slot 0 (Jack)"). */
    asb_pop_int(s);
    asb_push_int(s, -1);
}

static void api_322(asb_script_t *s)   /* [322] FUN_8c026de8  get_level_flag_bank50 (tentative) */
{
    /* DC: pops 1 int, forwards it to FUN_8c094db6, then checks the
     * result through FUN_8c07100c(0x50, result) — the same generic
     * named/numbered condition-flag-checker primitive seen elsewhere
     * this session with different flag IDs (0xbe room-registration,
     * 0x84 Game Over trigger) — and pushes the final result. Ground-
     * truthed via FUN_8c026de8 (todo.md's "Block 2 deep pass, batch 16"
     * find). Neither FUN_8c094db6 nor that flag table is modeled on
     * this port, so pop the value and push a 0 sentinel (previous stub
     * did neither — same bug class as API[397] etc.).
     *
     * IMPLEMENTED 2026-07-29: the flag table now exists (see the
     * condition-flag bank block near g_asb_flags). Note the resolver is
     * FUN_8c094db6, a *different* per-level base table from banks 0/0x10's
     * FUN_8c094d98 — both bases are 0 here, but bank 0x50 is a distinct
     * record either way, so they cannot collide. */
    asb_push_int(s, asb_cond_flag_get(0x50, asb_level_flag_bit_alt(asb_pop_int(s))));
}

static void api_323(asb_script_t *s)   /* [323] FUN_8c026e2c  set_level_flag_bank50 (tentative) */
{
    /* DC: pops 1 int, forwards it to FUN_8c094db6, then calls
     * FUN_8c070f98(0x50, result, 0) — the write-side counterpart of the
     * same flag-ID-0x50 condition-flag primitive as API[322] above, no
     * return value. Ground-truthed via FUN_8c026e2c. Pop the value
     * (previous stub popped nothing — same bug class as API[397] etc.).
     *
     * IMPLEMENTED 2026-07-29. Label mismatch worth keeping in view: the
     * name says "set", but the ground truth is FUN_8c070f98(…, 0), which
     * *clears*. The decompile wins; the name is left alone so it still
     * matches the table position everything else cites. */
    asb_cond_flag_set(0x50, asb_level_flag_bit_alt(asb_pop_int(s)), 0);
}

static void api_324(asb_script_t *s)   /* [324] FUN_8c026e64  noop_324 (confirmed) */
{
    /* DC: confirmed genuine no-op (empty function body, no params).
     * Ground-truthed via FUN_8c026e64 — correct shape already. */
    (void)s;
}

static void api_325(asb_script_t *s)   /* [325] FUN_8c026e6e  set_indexed_record_field_0(index, value) -- was mislabeled "set_object_state" */
{
    /* CORRECTED 2026-07-25. The old name "set_object_state" was an
     * unverified guess and is wrong: this does not touch a GameObject at
     * all. `FUN_8c026e6e` pops 2 ints and calls `FUN_8c08fad0(value,
     * index)`, whose entire body is
     *     *(u32 *)(&DAT_8c14db04 + index * 0x80) = value;
     * i.e. a store into field 0 of a fixed 0x80-stride record table --
     * a different table from the object manager, the object-type
     * descriptor table (`_DAT_8c24dab8`) and the resource tables. What
     * that table holds was not traced. 60 real corpus call sites across
     * only 7 scripts, a concentration that fits per-level bookkeeping
     * rather than a general per-object setter.
     *
     * Found while working the `tools/wiring_inventory.py` HAVE list: the
     * tool had classified this as implementable *because of its wrong
     * name*, which is a useful reminder that the inventory inherits the
     * accuracy of the labels it reads. Label-only fix; pop shape was
     * already correct. Not implementable -- no such table exists here. */
    asb_pop_int(s);
    asb_pop_int(s);
}

static void api_326(asb_script_t *s)   /* [326] reset_object_type_registry (tentative) — FUN_8c026ea0 -> FUN_8c08fa9c */
{
    /* DC: takes no VM operand — forwards the calling script's own pointer
     * into FUN_8c08fa9c, which bulk-sets all 101 entries of the same
     * table `API[314]`/`[315]` operate on to `1` at record offset 0 (a
     * separate "valid/available" field 0xc bytes before the type-id
     * field those two write/read) — reads as initializing the registry
     * to "all slots available" before the level's boss/credits-adjacent
     * scripting starts registering type IDs into it. Ground-truthed via
     * FUN_8c026ea0 -> FUN_8c08fa9c. No such registry exists on this
     * port, so this stays a no-op. Correct empty shape already. */
    (void)s;
}

static void api_327(asb_script_t *s)   /* [327] show_multiline_message(text_ref) -> line_count — FUN_8c027094 -> FUN_8c0c83b8 -> FUN_8c0c8130 */
{
    /* DC: pops 1 ref (text_ref), forwards it to FUN_8c0c8130 (via a thin
     * wrapper resetting `_DAT_8c270b40 = 0`, likely a "selected line"
     * index). FUN_8c0c8130 splits `text_ref` on `:` delimiters into up to
     * 150 (0x96) segments/lines, measures each segment's pixel width via
     * the confirmed `Font_Estile` font resource (`FUN_8c0e9ab4`), tracks
     * the max width and total box height for auto-sizing, saves/restores
     * the scene-transition state around a fixed **mode 8** (via the
     * confirmed `FUN_8c073870`/`FUN_8c073980` transition dispatcher —
     * same family as the `API[147]` camera-queue and `API[477]` special-
     * interaction-mode calls, each with their own fixed mode), and
     * returns the resulting line count. Reads as **"show a colon-
     * delimited multi-line message box, auto-sized to its content"**.
     * Ground-truthed via FUN_8c027094 -> FUN_8c0c83b8 -> FUN_8c0c8130.
     * No message-box system exists on this port, so this stays a no-op.
     * Pop the ref and push a 0 sentinel (previous stub did neither —
     * same bug class as API[397] etc.). */
    asb_pop_ref(s);
    asb_push_int(s, 0);
}

static void api_328(asb_script_t *s)   /* [328] FUN_8c0270c8  activate_grid_row (tentative) */
{
    /* DC: pops 1 int (row_index) and forwards to FUN_8c0489e8, which
     * writes `1` into 2 fields: `&DAT_8c1492ec + row_index*0x6c` --
     * the identical `0x6c`-byte-stride row table `API[329]`/
     * `place_object_in_grid_cell` above already ground-truthed -- and
     * a parallel single-int-per-row array at a 2nd base. Reads as
     * "mark this grid row active/unlocked," a companion setup call to
     * the grid-cell placement system. **This is one of the 2 real
     * DC scripts with a genuine stack-underflow warning on this port**
     * (`S37_39_MALL_SEWER.ASB`) -- confirmed here that this specific
     * API's own pop shape (1 int) already exactly matches the real DC
     * function's single pop call, so the warning isn't caused by a
     * wrong pop-count for this API specifically; it's the already-
     * documented architectural gap (this port's per-script VM stack
     * vs. the DC's single shared global stack, `todo.md`'s "known
     * issues" list) manifesting in this script, not a new bug found
     * here. 33 real corpus call sites across 13 scripts. Ground-
     * truthed via FUN_8c0270c8/FUN_8c0489e8; see API[329] above for
     * the shared grid-table writeup. No such grid system exists on
     * this port, so pop shape was already correct (label-only fix). */
    asb_pop_int(s);
}

static void api_329(asb_script_t *s)   /* [329] FUN_8c0270f0  place_object_in_grid_cell (tentative) */
{
    /* DC: pops (col_index, row_index, object_ref) and forwards to
     * FUN_8c048842(object_ref, row_index, col_index): indexes a
     * `0x6c`-byte-stride row table (`&DAT_8c149290`/`&PTR_DAT_
     * 8c149284`/`&DAT_8c149288`) by `row_index`, computes a world
     * position from per-row scale/offset float arrays combined with
     * `col_index`, and writes the result into the object's position
     * via **`FUN_8c011130`** -- the exact confirmed position-store
     * utility `API[18]`/`set_object_position` above already ground-
     * truthed (called here as `FUN_8c011130(object_ref+8, &computed_
     * position)`, the identical calling convention). Finally marks a
     * per-cell occupancy-style flag `=1` in a parallel array. Reads
     * as "place this object at the world position corresponding to
     * grid cell (row, col)" -- a 2D-grid-to-world-position placement
     * primitive, plausibly for a puzzle/inventory-grid or a crowd/
     * formation placement system (not confirmed by any string). 55
     * real corpus call sites across 13 scripts (~4/script, consistent
     * with placing several objects into a grid within specific
     * scripts). Ground-truthed via FUN_8c0270f0/FUN_8c048842/
     * FUN_8c011130. No such grid-placement system exists on this
     * port, so pop the 3 values to keep the stack balanced (previous
     * stub already did this correctly -- label-only fix). */
    asb_pop_int(s); asb_pop_int(s); asb_pop_int(s);
}

/* ---------------------------------------------------------------------------
 * API[330]/[331] — the perception-target registry
 *
 * CORRECTED 2026-07-31. These two, together with API[177]/[263]/[198]/[262]
 * above, were filed as a "per-object dynamic lighting" cluster. They are not
 * lighting. Nothing anywhere in the chain that creates, dispatches, scores or
 * consumes these records touches a colour, an intensity, a light table or the
 * renderer. They are the engine's **perception / lock-on target registry**:
 * the thing that decides what an enemy can notice and what the player can
 * lock onto.
 *
 * The mislabel is the same failure mode as API[24], API[142]/[143]/[144] and
 * API[379] before it — a name guessed from dispatch-table position, then
 * treated as established. Here it never reached code (both handlers were
 * balanced no-ops), but it *was* the top item on todo.md's backlog: "wire up
 * per-object lighting, ~800 call sites". That subsystem does not exist.
 *
 * The record — FUN_8c0e6084, 0x1c bytes, in a level-scoped array at
 * 0x8c2d3b34 with its live count at 0x8c2d3b30. Field map read off the SH-4,
 * not the decompiler (Ghidra folds the two FP arguments into a bogus
 * CONCAT44 of the literal-pool entry that holds FUN_8c0e6084's own address):
 *
 *     +0x00  int    class       r4
 *     +0x04  int    enabled     r5   <- API[331] writes exactly this
 *     +0x08  int    audience    r6
 *     +0x0c  int    (list flag) always 0 at creation
 *     +0x10  int    owner obj   r7
 *     +0x14  float  range       fr4
 *     +0x18  float  weight      fr5
 *
 * `audience` is a bitmask over who gets to perceive the record, applied
 * immediately by FUN_8c0e5fde: bit 1 appends it to the player's list at
 * 0x8c2e1c80, bit 2 to *every* AI record's own list at `+0x8c` (the
 * 0x4d3c-stride enemy array). That +0x8c offset is independently confirmed:
 * API[198]/FUN_8c024878 registers into `object+0x8c` through the same
 * appender FUN_8c0e61c0.
 *
 * Scoring and consumption — FUN_8c05cf60, run per enemy over its own +0x8c
 * list, is the clincher:
 *
 *     if (record[+0x04] == 0)  score = 0;             // disabled
 *     else switch (record[+0x00]) {                   // class
 *         case 0: score = _DAT_8c235594 ? 100 : 1;    // always noticed
 *         case 1: score = 0;                          // inert to enemies
 *         case 2: // world position of record[+0x10]'s owner, then a
 *                 // line-of-sight/reachability test (FUN_8c01e0c4), a
 *                 // distance compare, and FUN_8c05d12c for the score
 *         case 3: score = 0;
 *     }
 *
 * The best-scoring entry (FUN_8c0e6232, max wins) is stored at `enemy+0xb0`
 * — the enemy's current perception target — and if its class is 2 the enemy
 * gets alert bit 0x2000000 via FUN_8c05ddcc, the already-ground-truthed
 * alert-flag setter behind API[178]. `record[+0x10]` being dereferenced there
 * as the owner object cross-confirms the register map above.
 *
 * The player side uses the identical structure at `player+0x26c`/`+0x280`
 * (FUN_8c10dad4/FUN_8c10e0c0, the 0x8c10xxxx weapon/lock-on module), and the
 * developer overlay FUN_8c0ff6cc walks that list printing **"Target ID: %i"**
 * per entry — a string sitting in the literal pool right next to
 * `TransformHero.c`'s own error text.
 *
 * FUN_8c0e5fd4 zeroes the count; its only caller is the level-init function
 * FUN_8c094e6c, so the array is level-scoped, not per-frame.
 *
 * Corpus check across all 123 API[330] sites, which is what turns this from
 * a reading into a measurement: `enabled` is literal 1 at every single site;
 * `audience` is only ever 1 or 3, never a value outside the {1,2,3} that
 * FUN_8c0e5fde tests; `range` takes distance-shaped values (0, 11, 12, 20,
 * 30, 40, 50, 60) and `weight` takes 0.1/0.3/0.5/1.0.
 *
 * Not implemented, deliberately. This port has no AI perception and no
 * lock-on, and **no script in the 297-script corpus ever reads a target
 * record back** (API[177]/[263]/[198]/[262] all have 0 call sites), so a
 * registry here would be storage nothing consumes. Both handlers keep the
 * DC's exact stack shape.
 * ------------------------------------------------------------------------- */
/* The target/lock-on registry -- API[330] creates a record, API[331] toggles
 * one, and the enemy-perception code scores against them.
 *
 * DC shape: each record is reached through the OWNING OBJECT, at `obj+0x1ec`;
 * API[331] is literally `*(int*)(*(int*)(object+0x1ec) + 4) = value`. So an
 * object has at most one record, and the field offsets are known exactly:
 *
 *     +0x00  class     (1 / 2 / 4)
 *     +0x04  enabled   (1 at creation; API[331] flips it)
 *     +0x08  audience  (1 = player, 2 = AI)
 *     +0x10  owning object
 *     +0x14  range     (0 .. 60)
 *     +0x18  weight    (0.1 / 0.3 / 0.5 / 1)
 *
 * DELIBERATE DEVIATION: the DC keeps the pointer inside the object record, so
 * its lookup is O(1). Adding a field to `GameObject` for that would mean
 * editing a header this pass does not own, so the owner is stored IN the
 * record and looked up linearly instead. With ~193 records per level and only
 * script-rate access this costs nothing measurable, and it keeps the registry
 * self-contained -- but it is a divergence, so it is written down rather than
 * left for someone to discover.
 *
 * Nothing consumes these records yet: the DC's consumer is the perception
 * scorer (FUN_8c05cf60 tests `enabled` first and scores 0 on it), which this
 * port does not have. The registry is still worth filling -- it is what any
 * future lock-on or enemy-perception work reads, and API[331]'s 347 call
 * sites are currently flipping a bit that does not exist. */
#define ASB_TARGET_RECORDS_MAX 256

typedef struct {
    int   owner;      /* objman slot; DC: the object holding the +0x1ec pointer */
    int   cls;        /* +0x00 */
    int   enabled;    /* +0x04 */
    int   audience;   /* +0x08 */
    float range;      /* +0x14 */
    float weight;     /* +0x18 */
    int   used;
} AsbTargetRecord;

static AsbTargetRecord g_target_records[ASB_TARGET_RECORDS_MAX];
static int             g_target_record_count = 0;

static AsbTargetRecord *asb_target_find(int owner)
{
    for (int i = 0; i < g_target_record_count; i++)
        if (g_target_records[i].used && g_target_records[i].owner == owner)
            return &g_target_records[i];
    return NULL;
}

/* Same lifetime rule as the named-resource and vehicle tables: per level
 * script reload, never per archive. */
void asb_target_records_reset(void)
{
    memset(g_target_records, 0, sizeof(g_target_records));
    g_target_record_count = 0;
}

/* Is this object currently targetable? -1 when it has no record at all, which
 * a scorer must treat differently from "has a record but disabled". */
int asb_target_enabled(int owner)
{
    const AsbTargetRecord *r = asb_target_find(owner);
    return r ? r->enabled : -1;
}

/* The record's scoring inputs, for a future perception pass. Returns 0 when
 * the object has no record. */
int asb_target_params(int owner, int *cls, int *audience, float *range, float *weight)
{
    const AsbTargetRecord *r = asb_target_find(owner);
    if (!r) return 0;
    if (cls)      *cls      = r->cls;
    if (audience) *audience = r->audience;
    if (range)    *range    = r->range;
    if (weight)   *weight   = r->weight;
    return 1;
}

static void api_330(asb_script_t *s)   /* [330] FUN_8c029654  create_target_record */
{
    /* Push order (LIFO, so reverse of the pops below), verified against
     * DSO_MINE.ASB and 122 other scripts:
     *   class, enabled, audience, range, weight, object
     * 123 corpus call sites across 122 different scripts. Ground-truthed
     * via FUN_8c029654 + FUN_8c0e6084 (disassembled, see above).
     *
     * IMPLEMENTED 2026-08-19 (todo.md (263)) -- see g_target_records above
     * for the layout and for the one deliberate deviation. */
    int   owner    = asb_pop_int(s);    /* r7  -> +0x10  owning object    */
    float weight   = asb_pop_float(s);  /* fr5 -> +0x18                   */
    float range    = asb_pop_float(s);  /* fr4 -> +0x14                   */
    int   audience = asb_pop_int(s);    /* r6  -> +0x08  1=player, 2=AI   */
    int   enabled  = asb_pop_int(s);    /* r5  -> +0x04  always 1 here    */
    int   cls      = asb_pop_int(s);    /* r4  -> +0x00  class 1 / 2 / 4  */

    /* One record per object, because the DC reaches it through a single
     * pointer at obj+0x1ec -- a second create for the same object
     * overwrites rather than appends. */
    AsbTargetRecord *r = asb_target_find(owner);
    if (!r) {
        if (g_target_record_count >= ASB_TARGET_RECORDS_MAX) {
            fprintf(stderr, "[asb] create_target_record: registry full, object %d dropped\n", owner);
            return;
        }
        r = &g_target_records[g_target_record_count++];
        r->used  = 1;
        r->owner = owner;
    }
    r->cls      = cls;
    r->enabled  = enabled;
    r->audience = audience;
    r->range    = range;
    r->weight   = weight;

    /* First few only: the corpus creates ~193 of these per level, and one
     * line each would drown the log. */
    /* First few only, plus a total at the end -- the corpus creates enough of
     * these that one line each would drown the log. */
    if (g_target_record_count <= 3 || g_target_record_count % 25 == 0)
        fprintf(stderr, "[asb] target_record[%d] obj=%d class=%d audience=%d "
                "range=%.1f weight=%.2f\n",
                g_target_record_count - 1, owner, cls, audience,
                (double)range, (double)weight);
}

static void api_331(asb_script_t *s)   /* [331] FUN_8c0296c8  set_target_enabled */
{
    /* DC: `*(int*)(*(int*)(object+0x1ec) + 4) = value` — flips the
     * `enabled` field of that object's target record, the one
     * FUN_8c05cf60 tests first and scores 0 on. All **224** corpus call
     * sites have the identical shape `ADDR_A; DEREF_INT; PUSH_INT <n>`
     * with n literal 1 (120x) or 0 (104x): an object followed by a
     * boolean, nothing else. That, not the label, is why this is a
     * visibility toggle — roughly two toggles per created record, which
     * is what "make this thing targetable / stop being targetable"
     * looks like. Ground-truthed via FUN_8c0296c8.
     *
     * IMPLEMENTED 2026-08-19 (todo.md (263)).  The DC dereferences
     * `obj+0x1ec` without checking it, so a toggle on an object that never
     * got a record would fault there; here it is reported instead, which
     * also makes a script calling these two out of order visible. */
    int enabled = asb_pop_int(s);   /* pushed last */
    int owner   = asb_pop_int(s);

    AsbTargetRecord *r = asb_target_find(owner);
    if (!r) {
        static int warned = 0;
        if (++warned <= 3)
            fprintf(stderr, "[asb] set_target_enabled: object %d has no target record\n", owner);
        return;
    }
    r->enabled = enabled;
}

static void api_332(asb_script_t *s)   /* [332] FUN_8c029f78  get_current_language */
{
    /* 0=English, 1=German, 2=French, 3=Spanish, 4=Italian (DAT_8c152470) */
    asb_push_int(s, g_config.language);
}

static void api_333(asb_script_t *s)   /* [333] FUN_8c027160  pop_float_ref_discard (confirmed) */
{
    /* DC: pops 1 float, then pops 1 ref and discards it (bare
     * statement, result unused) — no return value. Confirmed via direct
     * inspection of FUN_8c0dc150/162/178 (all genuinely void(void), so
     * every shown call "argument" throughout this codebase is
     * decompiler noise, not a real parameter — the pop *count* per
     * distinct call site is always the ground truth). Ground-truthed
     * via FUN_8c027160. Pop the 2 values (previous stub popped nothing
     * — same bug class as API[397] etc.). */
    asb_pop_float(s);
    asb_pop_ref(s);
}

static void api_334(asb_script_t *s)   /* [334] FUN_8c02717e  noop_334 (confirmed) */
{
    /* DC: confirmed genuine no-op (empty function body, no params).
     * Ground-truthed via FUN_8c02717e — correct shape already. */
    (void)s;
}

static void api_335(asb_script_t *s)   /* [335] FUN_8c027190  noop_335 (confirmed) */
{
    /* DC: confirmed genuine no-op (empty function body, no params).
     * Ground-truthed via FUN_8c027190 — correct shape already. */
    (void)s;
}

static void api_336(asb_script_t *s)   /* [336] FUN_8c02719a  pop_float_discard */
{
    asb_pop_float(s);
}

static void api_337(asb_script_t *s)   /* [337] FUN_8c0271b4  pop_int_int_float_discard (confirmed) */
{
    /* DC: pops 2 ints then 1 float, all discarded (the float pop's
     * result is never assigned to anything), no return value. Ground-
     * truthed via FUN_8c0271b4. Pop the 3 values (previous stub popped
     * nothing — same bug class as API[397] etc.). */
    asb_pop_int(s);
    asb_pop_int(s);
    asb_pop_float(s);
}

static void api_338(asb_script_t *s)   /* [338] FUN_8c026eb8  trigger_flag_gated_transition (tentative) */
{
    /* DC: pops (duration_frames, id), scales `duration_frames` by the
     * confirmed per-frame delta-time globals (`DAT_8c147b38`/`_3c`,
     * the exact fields this project's core frame-timing updater,
     * `FUN_8c016df8`, writes), then forwards `(id, scaled_duration)`
     * to **FUN_8c0552c0**: resolves `id` to a record via `FUN_8c055508`
     * (early-out if a byte flag at `+3` is already set -- "already
     * triggered, skip"), then checks the confirmed **per-level flag-
     * bank primitive** (`FUN_8c094d98`+`FUN_8c07100c`, bank `0` -- the
     * exact mechanism `API[342]`/`get_level_flag_bank0` above exposes
     * to scripts) and, if that flag is set, **clears it** (via the
     * confirmed flag-clear primitive, `FUN_8c070f98`) and arms a one-
     * shot animated transition on the record: clamps duration to `>=1`
     * frame, sets the "in progress" flag (`+3=1`), and (if a 2nd gate
     * byte at `+2` is clear) computes a per-frame interpolation rate
     * from the difference of 2 stored `short` fields (`+8`-`+6`)
     * divided by the duration. Reads as "trigger a one-time, flag-
     * gated animated value transition for record `id`" -- plausibly a
     * license/mission-progress counter animation, given the tie to the
     * same per-level-flag mechanism this project's difficulty-tier/
     * unlock-progression investigation already connects to story/
     * unlock state. 58 real corpus call sites across 19 scripts.
     * Ground-truthed via FUN_8c026eb8/FUN_8c0552c0/FUN_8c094d98/
     * FUN_8c07100c. No such system exists on this port, so pop the 2
     * values to keep the stack balanced (previous stub already did
     * this correctly -- label-only fix).
     *
     * FLAG HALF IMPLEMENTED 2026-07-29. The animated-transition record
     * (FUN_8c055508's table) still has no equivalent here, but the flag
     * half is exact: FUN_8c0552c0's own decompile takes the bit straight
     * from its first parameter (`FUN_8c094d98((int)param_1)`), and the
     * wrapper FUN_8c026eb8 pops the duration first (scaling it by the
     * frame-time globals) and the id second — so first pop = duration.
     *
     * Losing the record does NOT make this fire repeatedly: the one-shot
     * behaviour comes from the flag itself, which this call clears, not
     * from the record's `+3` "in progress" byte, which is only a second
     * guard.
     *
     * IDENTIFIED 2026-08-20: the "animated-transition record" is a **door**.
     * FUN_8c055508's table is the DOOR runtime table (see API[344]/[345]),
     * and the two stored shorts the rate is computed from (`+6`, `+8`) are the
     * door's slide endpoints, while `+0xa` is its rotation amount and `+2`
     * selects between the two. So API[338] is open_door(id, duration) and
     * API[339] is its closing twin -- not a UI or progress-counter animation.
     * The guess was reasonable (it was inferred from the flag bank alone) and
     * it was wrong; the flag bank is shared, the record is a door.
     *
     * Now forwarded to the real thing. agd_door_move_forward() carries the
     * flag test and flag write itself, transcribed from FUN_8c0552c0, so the
     * local copy is gone rather than duplicated. What still does not happen is
     * the door *moving on screen*: the motion value advances every frame but
     * this port cannot yet pick the motion axis -- see agd_door_tick(). */
    /* The DC scales the popped frame count by its own delta-time globals
     * (DAT_8c147b38/_3c) before handing it on; those are a 60/50 Hz field
     * pair this port does not reproduce, so the count is passed through as
     * frames. 0 still means "apply instantly", which is the branch
     * FUN_8c055630 sits behind and the one the spawn-time init uses. */
    int dur = asb_pop_int(s);
    agd_door_move_forward(asb_pop_int(s), dur);
}

static void api_339(asb_script_t *s)   /* [339] FUN_8c026f04  trigger_flag_gated_transition_reverse (tentative) */
{
    /* DC: pops 2 ints (the first numerically scaled via a fixed-
     * constant multiply/add), forwards to **FUN_8c0553e4** -- now
     * traced (was "untraced" in an earlier deep pass). This is the
     * exact **opposite-direction sibling of `API[338]`/
     * `trigger_flag_gated_transition`** above: same `FUN_8c055508`/
     * `FUN_8c094d98`/`FUN_8c07100c` resolve-record/per-level-flag-bank
     * chain, but where `API[338]` checks if the flag **is set** and
     * clears it, this checks if the flag **is NOT set** (`!= 1`) and
     * **sets it** (`FUN_8c070f98(0, bit, 1)`), then arms the identical
     * kind of animated value transition on the resolved record
     * (interpolation rate computed from 2 stored fields over the
     * clamped duration). Reads as a real forward/backward pair for the
     * same flag-gated UI/counter animation -- `API[338]` = "play it
     * when the flag was on (and clear it)," `API[339]` = "play it
     * (the reverse direction) when the flag was off (and set it)."
     * 45 real corpus call sites across 17 scripts. Ground-truthed via
     * FUN_8c026f04/FUN_8c0553e4/FUN_8c094d98/FUN_8c07100c; see API[338]
     * above for the shared mechanism writeup. No such system exists on
     * this port, so pop the 2 values to keep the stack balanced
     * (previous stub already did this correctly -- label-only fix).
     *
     * FLAG HALF IMPLEMENTED 2026-07-29, mirroring API[338] — same pop
     * order, opposite test and opposite write (`!= 1` then set).
     *
     * IDENTIFIED + IMPLEMENTED 2026-08-20 alongside API[338]: this is the
     * closing direction of a door, FUN_8c0553e4, which differs from its twin
     * only in the direction of the flag test, the direction of the flag write,
     * and the sign of the slide interpolation (`+6`-`+8` instead of
     * `+8`-`+6`, starting from `+8` instead of `+6`). See API[338]. */
    /* The DC scales the popped frame count by its own delta-time globals
     * (DAT_8c147b38/_3c) before handing it on; those are a 60/50 Hz field
     * pair this port does not reproduce, so the count is passed through as
     * frames. 0 still means "apply instantly", which is the branch
     * FUN_8c055630 sits behind and the one the spawn-time init uses. */
    int dur = asb_pop_int(s);
    agd_door_move_reverse(asb_pop_int(s), dur);
}

static void api_340(asb_script_t *s)   /* [340] FUN_8c026f50  clear_level_flag_bank16 */
{
    /* DC: pops 1 int (per-level-relative flag index), forwards to
     * FUN_8c094d98(index) -> FUN_8c070f98(0x10, bit, 0) -- the exact same
     * resolve chain as the already-confirmed API[342]/get_level_flag_bank0
     * just above (per-level base + index -> global flag-bit position via
     * DAT_8c150e60/DAT_8c150e74), but hardcoded to bank 0x10 (16) and
     * clear-mode (3rd arg 0) rather than bank 0's read. Its immediate
     * sibling, FUN_8c026f8c/API[341] below, is identical except the 3rd
     * arg is 1 (set) -- a clean clear/set pair on flag bank 16, distinct
     * from bank 0's read-only API[342] and from the flag-gated animated-
     * transition pair API[338]/[339] above. 30 real corpus call sites
     * across 14 scripts (LICENCE_*04 race scripts, S01_04_MOVIE, and
     * several HQ/Mall/Bank *_AS scripts). Ground-truthed via
     * FUN_8c026f50/FUN_8c094d98/FUN_8c070f98. No such per-level flag-bank
     * system exists on this port, so pop the 1 value to keep the stack
     * balanced (previous stub already did this correctly -- label-only
     * fix).
     *
     * IMPLEMENTED 2026-07-29 — the bank table now exists, see the
     * condition-flag block near g_asb_flags. */
    asb_cond_flag_set(0x10, asb_level_flag_bit(asb_pop_int(s)), 0);
}

static void api_341(asb_script_t *s)   /* [341] FUN_8c026f8c  set_level_flag_bank16 */
{
    /* DC: identical shape to API[340] above but FUN_8c070f98(0x10, bit, 1)
     * -- sets rather than clears the same bank-16 flag bit. Ground-
     * truthed via FUN_8c026f8c. No such system exists on this port, so
     * pop the 1 value to keep the stack balanced (previous stub already
     * did this correctly -- label-only fix).
     *
     * IMPLEMENTED 2026-07-29, the write side of API[340] above. */
    asb_cond_flag_set(0x10, asb_level_flag_bit(asb_pop_int(s)), 1);
}

static void api_342(asb_script_t *s)   /* [342] FUN_8c026fc8  get_level_flag_bank0 */
{
    /* DC: pops 1 int (a per-level-relative flag index) and forwards
     * to FUN_8c0555fe -> FUN_8c094d98 -> FUN_8c07100c. Fully traced:
     * `FUN_8c094d98(index)` computes `level_flag_base[current_level] +
     * index` -- a per-level BASE offset (`DAT_8c150e60`-selected)
     * plus the popped index, giving a global flag-bit position -- then
     * `FUN_8c07100c(bank, bit)` is confirmed as a real generic bitset
     * checker (`(1 << (bit&0x1f)) & table[bank_word + (bit>>5)]`),
     * the exact "flag-bank" primitive this project has cited by
     * address for many sessions (e.g. the VRMenu-substitution flag
     * `FUN_8c07100c(0xbd,1)`, [[project_pause_menu]]) without ever
     * finding a script-facing getter for the *per-level* flag space
     * specifically. **This is that getter** -- `get_level_flag(index)`
     * on bank `0`, the first of (at least) 2 parallel per-level flag
     * categories (see `API[343]` below for bank `0x10`). 78 real
     * corpus call sites across 18 scripts. Ground-truthed via
     * FUN_8c026fc8/FUN_8c0555fe/FUN_8c094d98/FUN_8c07100c. No such
     * per-level flag system exists on this port, so pop the value and
     * push a placeholder (already the correct shape -- label-only
     * fix).
     *
     * IMPLEMENTED 2026-07-29. This is the single highest-impact getter in
     * the file: 69 of the 199 branches the whole script corpus makes on a
     * stub return value are this one (tools/getter_audit.py). Its writers
     * are API[338]/[339], now implemented too, so the flag can finally
     * change during play instead of being pinned at 0. */
    asb_push_int(s, asb_cond_flag_get(0, asb_level_flag_bit(asb_pop_int(s))));
}

static void api_343(asb_script_t *s)   /* [343] FUN_8c026ffc  get_level_flag_bank16 */
{
    /* DC: identical to API[342] above (same FUN_8c094d98 per-level
     * index computation), but reads bank `0x10` instead of bank `0`
     * via FUN_8c0555d4 -- a 2nd, parallel per-level flag category.
     * Exact semantic distinction between the 2 banks (e.g. "story
     * progress" vs. "collectible found" vs. some other category) not
     * individually confirmed. Ground-truthed via FUN_8c026ffc/
     * FUN_8c0555d4/FUN_8c094d98/FUN_8c07100c; see API[342] above for
     * the shared mechanism writeup. No such per-level flag system
     * exists on this port, so pop shape was already correct (label-
     * only fix).
     *
     * IMPLEMENTED 2026-07-29 — 31 further corpus branches, and unlike
     * bank 0 this one has a direct script-facing set/clear pair
     * (API[341]/[340]). */
    asb_push_int(s, asb_cond_flag_get(0x10, asb_level_flag_bit(asb_pop_int(s))));
}

static void api_344(asb_script_t *s)   /* [344] FUN_8c027030  find_door_by_object_handle (tentative) */
{
    /* DC: pops 1 int and forwards to FUN_8c055554 -- confirmed
     * operating on the exact `DOOR` runtime table (`DAT_8c14b0a0`/
     * `_DAT_8c233ea8`, `0x2c`-byte stride) `API[225]`/
     * `load_room_gamedata` above already ground-truthed spawning
     * doors into. Linearly scans for the record whose `+0xc` field
     * (the exact offset the AGD spawn loop stores each door's live
     * spawned-object handle into) matches the popped value, returning
     * that record's own leading field (offset `0`) if found, `-1`
     * otherwise. Reads as "given a door's spawned object handle, look
     * up its own door-table entry/id" -- a reverse lookup complementing
     * the AGD spawn loop's forward name→object direction. Exact
     * meaning of the returned leading field not confirmed. 55 real
     * corpus call sites across 30 scripts. Ground-truthed via
     * FUN_8c027030/FUN_8c055554; see API[225] above for the shared
     * `DOOR` table writeup. No such door table exists on this port,
     * so pop the value and push a placeholder (already the correct
     * shape -- label-only fix).
     *
     * BLOCKER NARROWED 2026-08-20 (todo.md (282)): "No such door table
     * exists on this port" is only half true. agd_loader.h parses the
     * DOOR table (AgdDoorInstance *doors / door_count). What is missing
     * is the runtime half: this port spawns only DYNO records as objects
     * (agd_dyno_spawn_all), so no door has a live object handle for this
     * lookup to match on. Implementing it means mirroring the DYNO
     * spawn+registry pass for doors -- 55 call sites across 30 scripts,
     * the biggest of the three findings. Not done in this pass.
     *
     * IMPLEMENTED 2026-08-20. The runtime half now exists: agd_door_spawn_all()
     * ports FUN_8c0c0d4c's first spawn loop, so every door in the room is a
     * real object with a handle, and agd_door_id_from_object() is a direct
     * transcription of FUN_8c055554. The "(tentative)" in the name above is
     * retired -- the record layout is confirmed field by field against the
     * section reader FUN_8c0c1c10 (see agd_loader.h). The returned leading
     * field, previously "exact meaning not confirmed", is the door id: it is
     * what FUN_8c055508 matches on and what API[338]/[339]/[345] pass around.
     * The placeholder was 0, which is a valid door id; -1 is the DC's own
     * not-found value. */
    asb_push_int(s, agd_door_id_from_object(asb_pop_int(s)));
}

static void api_345(asb_script_t *s)   /* [345] FUN_8c027060  get_transition_record_field_0xc (tentative) */
{
    /* DC: pops 1 int (id), resolves it via **`FUN_8c055508`** -- the
     * same record-resolver used by `API[338]`/`trigger_flag_gated_
     * transition` and `API[339]`/`..._reverse` above (which operate on
     * fields `+0x1c`/`+3`/`+2`/`+6`/`+8`/`+0xa`/`+0x10`/`+0x14` of the
     * same record type) -- and pushes field `+0xc`, a field those 2
     * APIs don't touch. Reads as a getter for this record type, the
     * natural counterpart to `API[338]`/`[339]`'s setters. 49 real
     * corpus call sites across 13 scripts. Ground-truthed via
     * FUN_8c027060/FUN_8c055508. That record type isn't modeled on
     * this port, so pop the value and push a sentinel (previous stub
     * did neither — same bug class as API[397] etc.).
     *
     * 2026-07-24: `+0xc`'s meaning ("an id echo? a linked-object
     * handle?") is now much better evidenced — `S27_HQ_3.ASB` has 2
     * real call sites where this API's result feeds DIRECTLY into
     * `API[21]`/`hide_object` and `API[22]`/`show_object` with zero
     * intervening instructions, and a 3rd where it feeds `API[17]`/
     * `get_object_position` as the handle argument (confirmed via the
     * exact pop-order match: 3 `ADDR_A` ref pushes follow this call,
     * then `CALL_API 17` pops all 4 in the order this API's own
     * writeup already ground-truthed). This strongly supports "linked-
     * object handle" over "id echo". **Safety fix**: the placeholder
     * was `0`, which — now that `API[17]`/`[21]`/`[22]` are real,
     * implemented effects on this port — would resolve via
     * `asb_resolve_obj(0)` to whatever real object occupies objman
     * slot `0` (commonly Jack), silently hiding/showing/repositioning
     * the player instead of safely no-op'ing. Changed to `-1`, which
     * `asb_resolve_obj()` already rejects via its `handle < 0` bounds
     * check, matching this codebase's established convention for this
     * exact hazard elsewhere (e.g. API[371]'s comment: "-1 prevents
     * callers from using slot 0 (Jack)").
     *
     * RESOLVED 2026-08-20 -- the record type is the **DOOR table**, and this
     * is get_door_object_handle(door_id). FUN_8c055508 scans DAT_8c14b0a0..
     * _DAT_8c233ea8 at stride 0x2c comparing the u16 at `+0`; that is the
     * door table the AGD loader's first spawn loop fills, byte for byte the
     * same bounds API[344] scans in the other direction. `+0xc` is where that
     * spawn loop stores each door's spawned object -- so the 2024 reading
     * ("linked-object handle", inferred from the API[21]/[22]/[17] call
     * sites) was right, and the object it hands back is the door itself.
     * Scripts hiding and showing the value this returns are opening and
     * closing doors the crude way. The tentative name is retired.
     *
     * Implemented against the real table now that agd_door_spawn_all() fills
     * it; -1 survives as the not-found value, which is also the DC's. */
    asb_push_int(s, agd_door_object_from_id(asb_pop_int(s)));
}

static void api_346(asb_script_t *s)   /* [346] set_indicator_value (tentative) — FUN_8c0271fc -> FUN_8c0822cc */
{
    /* DC: pops 4 ints (FIFO: id, param2, param3, mode — last-popped
     * `mode` was the first ASB-pushed arg), forwards to FUN_8c0822cc —
     * the already-documented HUD text-indicator system (118 IDs, 8
     * concurrent 0x3c-byte slots, bounds-checked with the real error
     * string "Indicator was out of range" and slot-overflow string
     * "Reached max amount of visible in..." — the exact same 2 strings
     * and slot count already confirmed via sibling API[347]/
     * set_indicator_visible). New detail this pass: the `mode` argument
     * selects the indicator's live text SOURCE — mode `0` clears/formats
     * a fixed static buffer; any other mode indexes a small table at
     * `DAT_8c2e2f0c` (by `mode`) to pick a dynamic data source/format
     * template for the slot's text (that table isn't independently
     * documented elsewhere yet — a lead for a future pass, referenced
     * from `FUN_8c030e92`/`FUN_8c04da98`/`FUN_8c07b670`/`_75e`/`_7f8`/
     * `FUN_8c082588`/`FUN_8c09346c`/`FUN_8c118b40`). Reads as the HUD
     * indicator's content-setter, sibling to API[347]'s show/hide-only
     * toggle. Ground-truthed via FUN_8c0271fc/FUN_8c0822cc; see API[347]
     * below for the shared error-string/slot-count confirmation. No HUD
     * indicator system exists on this port, so pop the 4 values to keep
     * the stack balanced (previous stub popped nothing — same bug class
     * as API[397] etc.). */
    asb_pop_int(s);
    asb_pop_int(s);
    asb_pop_int(s);
    asb_pop_int(s);
}

static void api_347(asb_script_t *s)   /* [347] set_indicator_visible(id, visible) — FUN_8c027248 -> FUN_8c0824d0 */
{
    /* DC: pops 2 ints (visible, then id), forwards them to FUN_8c0824d0
     * as `FUN_8c0824d0(id, 0xf, visible)` (0xf a fixed constant baked
     * into this wrapper). FUN_8c0824d0 bounds-checks `id` against the
     * confirmed 118-slot indicator ID range (0-0x75, hard-errors
     * `"Indicator was out of range"` — the exact string this cluster was
     * originally found via), looks up the ID's assigned slot in the
     * confirmed 8-concurrent-slot pool (`FUN_8c0822cc`'s system,
     * todo.md batch 6), and either marks it hidden (`visible==0` ->
     * timer field set to `-1`) or re-arms it with a duration derived
     * from the fixed magnitude (`visible!=0` -> timer set to `-0xf`).
     * This is the exact function API[602]/show_menu_message_box's
     * dismiss path (`FUN_8c094758`) calls to hide indicator `0x6d`,
     * confirming the show/hide semantics. No return value.
     * Ground-truthed via FUN_8c027248 -> FUN_8c0824d0. Pop the 2 values
     * (previous stub popped nothing — same bug class as API[397] etc.). */
    asb_pop_int(s);
    asb_pop_int(s);
}

static void api_348(asb_script_t *s)   /* [348] FUN_8c0271e4  init_objective_indicator_widgets (tentative) */
{
    /* DC: takes no VM operand — forwards the calling script's own
     * pointer into FUN_8c08188c, the already-documented objective/
     * waypoint indicator-widget spawner (8 IndicatorItem + matching
     * IndicatorBG icon pairs). Ground-truthed via FUN_8c0271e4. No HUD
     * system exists on this port, so correct empty shape already. */
    (void)s;
}

static void api_349(asb_script_t *s)   /* [349] show_indicator(id, x, y, text_id, extra) — FUN_8c02727c -> FUN_8c082588 */
{
    /* DC: pops 5 ints in order (extra, text_id, y, x, id — reverse of the
     * call's own parameter order), forwards them to FUN_8c082588 as
     * `FUN_8c082588(id, x, y, text_id, extra)` — the create/activate
     * counterpart of API[347]/set_indicator_visible, same 118-ID/8-slot
     * pool and same `"Indicator was out of range"` bounds check (plus a
     * second hard-error, `"Reached max amount of visible in[dicators]"`,
     * when all 8 concurrent slots are full). Converts `x`/`y` into
     * normalized screen-space coordinates (divided by fixed screen-
     * dimension globals `_DAT_8c23fca0`/`_DAT_8c23fca4`), stores
     * `text_id` as the slot's text/type reference, and — only for a
     * freshly-allocated slot — arms its display timer with a squared
     * duration derived from `DAT_8c147b38`, the **same global**
     * API[186]/`set_enemy_ai_state`'s `detect_radius` squaring and the
     * still-unresolved API[535]/`net_op` both use. Reads as **"show a
     * world-space text/icon indicator (e.g. objective marker, name tag)
     * at a given screen position"**. No return value. Ground-truthed via
     * FUN_8c02727c -> FUN_8c082588. Pop the 5 values (previous stub
     * popped nothing — same bug class as API[397] etc.). */
    asb_pop_int(s);
    asb_pop_int(s);
    asb_pop_int(s);
    asb_pop_int(s);
    asb_pop_int(s);
}

static void api_350(asb_script_t *s)   /* [350] FUN_8c0272d0  register_target_marker(value) (tentative, low confidence) */
{
    /* DC: pops 1 int, forwards to FUN_8c082b48 — allocates a slot in a
     * small pool (`FUN_8c0817e8` free-slot search, 0x2c-byte stride),
     * storing the popped value as an id/handle, a fixed 20-frame
     * duration, a squared radius/size (computed from 2 globals), a
     * default RGB-looking color triple (3 more globals), and an active
     * flag. Separately, writes the popped value (as `u16`) into slot
     * `+8` of a "current target" object's own `+0x1a8` `{count,array}`
     * sub-array — the SAME generic per-object broadcast array
     * `API[26]`'s writeup already documented (there filled in bulk;
     * here written to one specific slot instead). Reads as registering
     * a timed, colored marker/indicator tied to a specific target
     * object — plausibly a radar blip, waypoint marker, or floating
     * damage/status indicator, not disambiguated. 7 real corpus call
     * sites e.g. `ANGELA_F1_AS.ASB`/`S22_GS_AS.ASB`. Ground-truthed via
     * FUN_8c0272d0/FUN_8c082b48. No such marker system exists on this
     * port, so pop the value (previous stub already did this correctly
     * — label-only fix). */
    asb_pop_int(s);
}

static void api_351(asb_script_t *s)   /* [351] FUN_8c0272f4  show_modal_message_box */
{
    /* DC: pops 2 refs (2 ADDR_B frame pointers, corpus-consistent 0xc
     * bytes apart -- almost certainly a 2nd string field/key, e.g. a
     * speaker-name/portrait id alongside the dialogue text, though the
     * exact role of the 1st popped value isn't individually confirmed)
     * and forwards to FUN_8c0a8600(arg_b, arg_a). That function looks
     * the 2nd arg up as a key in the identical per-level locale CSV
     * hash table (&DAT_8c14b658) API[237]/show_localized_dialogue_line
     * already ground-truthed -- confirmed via FUN_8c0260f4 (API[237]'s
     * own callee) using the exact same table -- falling back to the raw
     * ref if not found, then expands \n/\t/\\ escape sequences into a
     * fixed text buffer (something API[237]'s plain subtitle path does
     * NOT do). Unlike API[237], this does not just stage a buffer for a
     * passive per-frame subtitle renderer: it switches the game's global
     * mode to 10 (FUN_8c073870(10), saving the previous mode), runs a
     * full blocking per-frame loop (FUN_8c04efe0(0) -- pause-menu input,
     * scene update, the works) until that mode's own registered
     * exit-callback returns false, then restores the previous mode.
     * While active, a *different* on-screen font (`Font_Estile`, not
     * `Font_EstileSmall`) is drawn at a fixed position. This reads as a
     * genuine 2nd dialogue-display primitive distinct from API[237]: a
     * blocking, localized modal message/dialog box that pauses normal
     * script flow until dismissed, vs. API[237]'s fire-and-forget
     * subtitle line. **278 real corpus call sites across 33 scripts**
     * -- the single highest-usage previously-unlabeled stub found this
     * session, confirming this is real, load-bearing dialogue UI, not
     * an edge case. No modal message-box UI exists on this port, so pop
     * both refs to keep the stack balanced (previous stub already did
     * this correctly -- label-only fix). Ground-truthed via
     * FUN_8c0272f4/FUN_8c0a8600/FUN_8c07afd0/FUN_8c04efe0. */
    /* 2026-07-25: IMPLEMENTED, with one deliberate divergence. The 2nd
     * popped ref is the key the DC looks up in the locale table (the 1st
     * value's exact role was never individually confirmed -- it is treated
     * here as an optional title/speaker key, which is the reading its
     * corpus-consistent 0xc-byte frame spacing suggests). Escape sequences
     * (\n, \t, \\) are expanded exactly where the DC expands them.
     *
     * NOT MODAL: the DC runs a full blocking mode-10 loop that takes over
     * input until dismissed. This port has no such mode-switch mechanism,
     * and inventing one would mean guessing how it interacts with the
     * script VM's yield semantics -- a script expecting to resume after the
     * box closes could be left stalled or running. Showing the text
     * non-blockingly is the honest subset. See ui_text.c. */
    const char *body  = asb_pop_str(s);
    const char *title = asb_pop_str(s);
    asb_ensure_ui_text();
    ui_text_show_message_box(title, body);
}

static void api_352(asb_script_t *s)   /* [352] FUN_8c027324  show_modal_message_box_with_panel (tentative) */
{
    /* DC: identical pop shape and identical call to FUN_8c0a8600
     * (API[351]'s target, the localized blocking modal message box) as
     * a middle step, but bracketed by FUN_8c0822cc(0x73,0x140,0x1cc,
     * 0xf,0) before and FUN_8c0824d0(0x73,0xf,0) after. Those 2
     * functions are the real "on-screen Indicator" system (own error
     * strings recovered: "Indicator was out of range, contact a
     * programmer" for id > 0x75, "Reached max amount of visible
     * indicators..." for >8 concurrent) -- normally used for HUD
     * markers/icons at a world- or screen-space position with a
     * duration and color/style param. Slot id 0x73 (117, near the very
     * top of the valid 0-0x75 range) reads as a reserved indicator slot
     * repurposed as the message box's visible background panel: shown
     * right before the text call, torn down right after. So this is
     * API[351]'s same localized modal dialogue, just with a visible
     * background box drawn behind the text -- plausibly the real
     * in-game dialogue-box call, with API[351] itself used for a
     * borderless/overlay variant. Tentative: the exact visual
     * difference wasn't rendered/screenshotted to confirm, and slot
     * 0x73's "reserved for dialogue" role is inferred from its value
     * alone, not an explicit constant/string. 33 real corpus call sites
     * across 14 scripts. No modal message-box UI exists on this port,
     * so pop both refs to keep the stack balanced (previous stub
     * already did this correctly -- label-only fix). Ground-truthed via
     * FUN_8c027324/FUN_8c0822cc/FUN_8c0824d0; see API[351] above for
     * the shared FUN_8c0a8600 writeup. */
    asb_pop_ref(s);
    asb_pop_ref(s);
}

static void api_353(asb_script_t *s)   /* [353] FUN_8c0273b4  start_stream_slot (tentative) */
{
    /* CORRECTION (2026-07-22, corpus-usage ranking sweep round 3): this
     * whole cluster (API[353]/[354]/[355]/[356]/[359]-[361]) was labeled
     * "VMU save-state/status-tracking" in an earlier pass -- traced the
     * real chain end-to-end this pass and that's wrong. FUN_8c0273b4
     * forwards to FUN_8c02e43c -> FUN_8c02b210(slot, 0), which operates
     * on handle_table @ 0x8c18af28 (4-byte-stride per-slot decoder
     * handle) and the SAME path buffer @ 0x8c1f5068 (0x80 bytes/slot,
     * holding a "<name>.ADP" string) that API[359]'s confirmed
     * play_stream() writes into -- i.e. this is the ADX/ADPCM audio-
     * *streaming* subsystem (audio64.drv, libsofdec/mwa64, ".ADP" files
     * out of "\Streams\"), not VMU. FUN_8c02b210 issues playback for the
     * slot's already-loaded path via FUN_8c159536(handle, &path_buf[slot])
     * bracketed by 2 FUN_8c159170(handle,param2) calls, and stamps
     * &DAT_8c148814[slot]=2. Gated on the global streaming-ready flag
     * DAT_8c148704. Pops 1 int (slot). Ground-truthed via FUN_8c0273b4/
     * FUN_8c02e43c/FUN_8c02b210. See API[359] below for the fuller
     * writeup of the shared handle_table/path_buf/active_flags system.
     * No audio-streaming system exists on this port, so pop the value to
     * keep the stack balanced (previous stub popped nothing — same bug
     * class as API[397] etc.). */
    asb_pop_int(s);
}

static void api_354(asb_script_t *s)   /* [354] FUN_8c0273dc  stop_stream_slot (tentative) */
{
    /* CORRECTION: same audio-stream cluster as API[353] above, not VMU
     * (see that comment for the corrected cluster identification).
     * FUN_8c0273dc forwards to FUN_8c02e400 -> FUN_8c02b77c(slot): if
     * handle_table[slot] is non-zero, calls FUN_8c158d50(handle) (the
     * same "stop" primitive API[355]'s stop-all uses), then stamps
     * &DAT_8c148814[slot]=3 (a distinct "stopped" state from API[353]'s
     * 2). Pops 1 int (slot). Ground-truthed via FUN_8c0273dc/
     * FUN_8c02b77c. Pop the value (previous stub popped nothing — same
     * bug class as API[397] etc.). */
    asb_pop_int(s);
}

static void api_355(asb_script_t *s)   /* [355] FUN_8c027422  stop_all_stream_slots (tentative, corrected) */
{
    /* CORRECTION (2026-07-22): the previous comment here ("closes up to
     * 4 VMU handles") was itself wrong about *what* is being closed --
     * re-traced the full chain (FUN_8c027422 -> FUN_8c02e472 ->
     * FUN_8c02b920) and it operates on the identical handle_table @
     * 0x8c18af28 the rest of this cluster uses for audio-stream decoder
     * handles (see API[353]/[359]), not VMU file handles. FUN_8c02b920
     * loops all 4 slots calling FUN_8c158d50(handle) ("stop"), busy-
     * waits ~1,000,000 iterations (a real hardware-drain delay, not a
     * VMU polling loop), then loops all 4 slots again calling
     * FUN_8c158a1e(handle) ("destroy") and zeroing the slot. Reads as a
     * full audio-stream-subsystem shutdown (e.g. on level exit), not an
     * inventory or VMU operation -- the still-earlier "inventory_op"
     * guess this row already retracted stays retracted; this just fixes
     * *what* FUN_8c02b920 actually closes. No audio-streaming system
     * exists on this port, so a no-op is the actually-correct behavior
     * here, not just an unimplemented stub. */
    (void)s;
}

static void api_356(asb_script_t *s)   /* [356] FUN_8c027444  set_stream_pending_value (tentative) */
{
    /* CORRECTION: same audio-stream cluster as API[353] above, not VMU.
     * FUN_8c027444 pops 1 float and forwards (through FPU-paired-single
     * register noise) to FUN_8c02e4dc -> FUN_8c02b9a0. Unlike its
     * siblings, FUN_8c02b9a0 does NOT index handle_table/active_flags by
     * slot at all -- it writes into a small 2-value double-buffer
     * (DAT_8c148710/DAT_8c14870c/_DAT_8c148714, shape ambiguous under
     * the same FPSCR-paired-single decompiler artifact seen elsewhere in
     * this project), reading as a single global pending/fade value
     * (plausibly a master stream volume or crossfade target) rather than
     * a per-slot field. Not confidently resolved beyond "some kind of
     * global streaming parameter, distinct from the per-slot handle
     * cluster." Ground-truthed via FUN_8c027444/FUN_8c02b9a0. Pop the
     * value (previous stub popped nothing — same bug class as API[397]
     * etc.). */
    asb_pop_float(s);
}

/* Jack's weapon submeshes, hidden together by API[613] (equip toggle) and
 * API[357] (entering a captured camera sequence).  One list, two callers: the
 * DC hides them through the same FUN_8c101f9c in both paths, so letting the
 * two drift apart here would be a bug waiting to happen. */
static void asb_hide_weapon_surfaces(AOBModel *model)
{
    static const char *const k_weapon_surfaces[] = {
        "Wp_Gun", "DesertEagle01", "MainWeapon", "Black_Guardian",
        "Wp_Flame", "Flame", "Wp_Gun_Flame", "Wp_Spas", "Wp_Spas02",
        "Wp_Spas_Flame", "Wp_Mp5", "Wp_Mp5_Flame",
    };
    for (size_t i = 0; i < sizeof(k_weapon_surfaces) / sizeof(k_weapon_surfaces[0]); i++)
        aob_set_surface_visible_by_name(model, k_weapon_surfaces[i], 0);
}

static void api_357(asb_script_t *s)   /* [357] FUN_8c027462  enter_captured_camera_sequence */
{
    /* DC: was a bare no-op stub popping nothing despite the real function
     * taking and using 1 real int -- a genuine stack-imbalance bug (same
     * class as API[397] etc.), fixed here.
     *
     * FUN_8c027462 is a thin wrapper forwarding straight into FUN_8c01afb0,
     * a real "enter a captured/scripted camera sequence" trigger: hides
     * all of Jack's weapon submeshes (FUN_8c101f9c, the same hide-all
     * function the "Gadget / weapon use" row's per-frame tick calls),
     * defers the current gadget (FUN_8c1020b4), switches the game mode/
     * input context to 0x11 (FUN_8c08e704 -- "game mode" and "input
     * context" are the same number, see AGENTS.md), starts the confirmed
     * AGD `PATH` waypoint pathfinder toward node 0 (FUN_8c0204e8, see
     * todo.md's "Enemy AI navigation" row), then activates camera slot 0
     * (FUN_8c032a72) after setting its mode-flags bit `0x1000` via
     * FUN_8c03550c(1) -- the previously-unresolved "set by some runtime
     * path outside the ctor, not yet found" gap flagged in the
     * "Third-person follow camera" row's camera-mode dispatcher writeup.
     * `param_1` itself (the one real argument) feeds into a position/
     * vector build via FUN_8c09acc8, not the mode selection. Ground-
     * truthed via FUN_8c027462/FUN_8c01afb0/FUN_8c03550c.
     *
     * PARTLY IMPLEMENTED 2026-08-19 (todo.md (259)).  "No cutscene-capture
     * camera system exists" still holds for the camera half -- there is no
     * camera-slot table and no `0x1000` mode-flag bit here.  Two of the
     * four things this trigger does DO have a home:
     *
     *   - the mode/input-context switch to 0x11, a plain `game_mode_set`
     *     since API[223]/[224] were wired;
     *   - hiding Jack's weapon submeshes, which API[613] already does via
     *     `aob_set_surface_visible_by_name`.
     *
     * The weapon-name list is now shared with API[613] instead of copied,
     * because the DC hides them through the same FUN_8c101f9c in both
     * paths -- two copies here would be a divergence waiting to happen.
     * Not reproduced: the gadget deferral, the pathfinder start toward
     * node 0, and the camera activation. */
    int arg = asb_pop_int(s);
    game_mode_set(0x11);
    GameObject *player = asb_resolve_obj(g_asb_player_slot);
    if (player && player->aob_model)
        asb_hide_weapon_surfaces(player->aob_model);
    fprintf(stderr, "[asb] enter_captured_camera_sequence: arg=%d, mode -> 17\n", arg);
}

static void api_358(asb_script_t *s)   /* [358] FUN_8c02abbc  pop_int_discard (confirmed) */
{
    /* DC: pops 1 int and discards it (bare statement, result unused),
     * no return value — a pop-and-discard no-op. Ground-truthed via
     * FUN_8c02abbc. Pop the value (previous stub popped nothing — same
     * bug class as API[397] etc.). */
    asb_pop_int(s);
}

static void api_359(asb_script_t *s)   /* [359] FUN_8c027380  play_stream (tentative) */
{
    /* CORRECTION (2026-07-22, corpus-usage ranking sweep round 3): not
     * VMU (see API[353]'s comment for the cluster-wide correction).
     * Pops 1 ref (stream name) then 1 int (channel slot), forwards to
     * FUN_8c02e41c -> FUN_8c02b292(slot, name_ref) -- confirmed real
     * "load and start a named ADPCM stream" call: gated on the global
     * DAT_8c148704 streaming-ready flag; if handle_table[slot]
     * (@0x8c18af28) already holds a handle, stops+destroys it first
     * (FUN_8c158d50/FUN_8c158a1e); allocates a new ~108KB decoder via
     * FUN_8c15884c(2, ...) (SJRBF_Create-style ring buffer, per the ADX/
     * libsofdec string table); sets prep state (FUN_8c159076(handle,2));
     * sets default volume 1.0; then strcpy's the name into the per-slot
     * 0x80-byte path buffer @ 0x8c1f5068 and strcat's the literal
     * ".ADP" extension (both string addresses recovered directly from
     * 1ST_READ.BIN's rodata, alongside sibling literals "STREAM %d (%s,
     * %d, %f)", "ACTIVE", "ADXT_STAT_PLAYING" etc. and driver strings
     * "audio64.drv"/"Driver file missing 'Audio64.drv'"), finally
     * setting &DAT_8c148814[slot]=1 (active). 21 real corpus call sites
     * concentrated in LEILA_OFFICE_AS.ASB (VR training level) plus one
     * other script -- consistent with triggering many distinct voice-
     * over/dialogue or ambient cues through a scripted sequence rather
     * than a one-time init. Ground-truthed via FUN_8c027380/FUN_8c02b292.
     * No ADX audio-streaming system exists on this port (this port's
     * `audio64.c`/`sofdec.c` are stubs), so pop the 2 values to keep the
     * stack balanced (previous stub popped nothing — same bug class as
     * API[397] etc.). */
    asb_pop_ref(s);
    asb_pop_int(s);
}

static void api_360(asb_script_t *s)   /* [360] FUN_8c0274e0  pause_stream_slot (tentative) */
{
    /* CORRECTION: same audio-stream cluster as API[353]/[359] above, not
     * VMU. FUN_8c0274e0 forwards to FUN_8c02e4a8 -> FUN_8c02b9c0(slot):
     * if handle_table[slot] is set, calls FUN_8c1591c8(handle, 1) --
     * its sibling API[361]/FUN_8c02b9f4 calls the identical primitive
     * with `0` instead, the classic pause(1)/resume(0) shape. Pops 1 int
     * (slot). Ground-truthed via FUN_8c0274e0/FUN_8c02b9c0. Pop the
     * value (previous stub popped nothing — same bug class as API[397]
     * etc.). */
    asb_pop_int(s);
}

static void api_361(asb_script_t *s)   /* [361] FUN_8c0274b8  resume_stream_slot (tentative) */
{
    /* CORRECTION: same audio-stream cluster as API[353]/[359] above, not
     * VMU. FUN_8c0274b8 forwards to FUN_8c02e4be -> FUN_8c02b9f4(slot):
     * if handle_table[slot] is set, calls FUN_8c1591c8(handle, 0) -- the
     * resume counterpart to API[360]'s pause (same primitive, opposite
     * mode value). Pops 1 int (slot). Ground-truthed via FUN_8c0274b8/
     * FUN_8c02b9f4. Pop the value (previous stub popped nothing — same
     * bug class as API[397] etc.). */
    asb_pop_int(s);
}

static void api_362(asb_script_t *s)   /* [362] destroy_stream_slot (tentative, corrected) — FUN_8c027404 -> FUN_8c02e45c -> FUN_8c02b7b8 */
{
    /* CORRECTION (2026-07-22, corpus-usage ranking sweep round 3): this
     * closes the last 2 unchecked members flagged when the wider
     * "VMU save-state cluster" (API[353] above) was corrected to ADX
     * audio-streaming earlier this session — re-traced now and both
     * ARE part of that same audio-stream system, not VMU. FUN_8c02b7b8
     * operates on the confirmed per-slot decoder-handle table
     * (`param_1*4 + 0x8c18af28`): if the slot has a live handle, calls
     * the confirmed "stop" (`FUN_8c158d50`) then "destroy" (`FUN_8c158a1e`)
     * primitives — the same pair `API[355]`/`stop_all_stream_slots` uses
     * in its loop — then zeroes the slot. This is the single-slot
     * version of API[355]'s stop-all. Pops 1 int (slot). Ground-truthed
     * via FUN_8c027404/FUN_8c02e45c/FUN_8c02b7b8; see API[353]/[355]
     * above for the shared cluster. No ADX audio-streaming system exists
     * on this port, so pop the value to keep the stack balanced
     * (previous stub popped nothing — same bug class as API[397] etc.). */
    asb_pop_int(s);
}

static void api_363(asb_script_t *s)   /* [363] set_stream_pending_value2 (tentative, corrected) — FUN_8c027508 -> FUN_8c02e488 -> FUN_8c02b804 */
{
    /* CORRECTION: not VMU (see API[362]/[353] above). FUN_8c02e488
     * forwards to FUN_8c02b804 — the exact same crossfade/attenuation
     * function this session already confirmed for `API[356]`'s
     * `set_stream_pending_value` and `API[364]`'s `set_audio_stream_fade`
     * chain. Pops 1 float then 1 int (2 total — re-counted via this
     * session's automated pop/push audit, tools/pop_push_audit.py; the
     * original implementation only popped the float). Ground-truthed via
     * FUN_8c027508/FUN_8c02e488/FUN_8c02b804; see API[356]/[364] above
     * for the shared crossfade primitive. No ADX audio-streaming system
     * exists on this port. */
    asb_pop_float(s);
    asb_pop_int(s);
}

static void api_364(asb_script_t *s)   /* [364] set_audio_stream_fade (tentative, corrected) — FUN_8c02753c -> FUN_8c02e4f8 -> FUN_8c02b8b8 -> FUN_8c02b804 */
{
    /* CORRECTION (2026-07-22, corpus-usage ranking sweep round 3):
     * resolves the flagged open question from this session's API[353]
     * cluster correction (todo.md: "API[362]-[364] ... not re-checked
     * this pass") -- re-traced end to end and API[364] IS part of the
     * same ADX/ADPCM audio-streaming subsystem, not VMU. Pops 1 float
     * (target value) then 1 int (channel index), forwards through
     * FUN_8c02e4f8 -> FUN_8c02b8b8, which writes `value` into a
     * per-channel fade-target table @ `0x8c1f5284` and calls
     * FUN_8c02b804(old_value, index) -- the same FUN_8c02b804 already
     * confirmed this session as part of the API[356] cluster. It
     * recomputes a crossfade weight against the confirmed per-frame
     * master-fade double-buffer (`DAT_8c148710`/`DAT_8c14870c`),
     * converts to an ADX attenuation clamped at the classic CRI-ADX
     * "silence floor" `-0x3c0` (-960, 0.1dB units), and — only if the
     * confirmed per-slot decoder-handle table @ `0x8c18af28` has a live
     * handle for that channel — calls `FUN_8c158f1a(handle, atten)`
     * (an `0x8c158xxx`/`0x8c159xxx`-range ADXT-library call, the same
     * numeric cluster as the other confirmed ADXT primitives). The
     * subsystem's own init function (`FUN_8c02b6a0`) literally calls
     * `r10_libsofdec_a__ADXT_Init()` and sets the confirmed streaming-
     * ready flag `DAT_8c148704=1` -- unambiguous confirmation this is
     * Sega/CRI's libsofdec ADXT streaming middleware. Ground-truthed via
     * FUN_8c02753c/FUN_8c02e4f8/FUN_8c02b8b8/FUN_8c02b804/FUN_8c02b6a0;
     * see API[353] above for the wider cluster correction. `API[362]`/
     * `[363]` were NOT re-checked this pass — still flagged, don't
     * assume VMU or audio for them without re-tracing. No ADX audio-
     * streaming system exists on this port, so pop the 2 values to keep
     * the stack balanced (previous stub already did this correctly —
     * label-only fix). */
    asb_pop_float(s);
    asb_pop_int(s);
}

static void api_365(asb_script_t *s)   /* [365] FUN_8c027498  push_minus1 */
{
    asb_push_int(s, -1);
}

static void api_366(asb_script_t *s)   /* [366] FUN_8c027570  get_id_from_ref */
{
    void *ref = asb_pop_ref(s);
    if (!ref) { asb_push_int(s, -1); return; }

    /* Validate as printable string before any string operations */
    const char *name = (const char *)ref;
    int valid = (name[0] >= 0x20 && name[0] <= 0x7e);
    if (valid) {
        /* First: global entity registry (populated by API[199]) */
        int reg = asb_entity_registry_get(name);
        if (reg != -1) { asb_push_int(s, reg); return; }
    }

    ObjectManager *mgr = objman_get_global();
    /* Second: pointer identity match (DC runtime object pointer) */
    for (int i = 0; i < mgr->count; i++) {
        if ((void*)mgr->slots[i] == ref) { asb_push_int(s, i); return; }
    }
    /* Third: objman name-based substring match */
    if (valid && name[0]) {
        for (int i = 0; i < mgr->count; i++) {
            if (mgr->slots[i] && strncasecmp(mgr->slots[i]->name, name, 63) == 0) {
                asb_push_int(s, i);
                return;
            }
        }
    }

    /* CORRECTED 2026-07-25. On the DC this is not an object lookup at all:
     * FUN_8c027570 forwards straight to FUN_8c02c58e, a get-or-create
     * string registry (linear scan of a 0x84-stride name table, strcpy +
     * count bump on miss, slot index returned either way). The corpus
     * confirms the usage -- `ADDR_B <string> ; CALL_API 366` immediately
     * before a sound-emitter registration.
     *
     * The object-resolution paths above are kept rather than replaced:
     * other implemented APIs on this port already consume API[366]'s
     * result as an object handle, and nothing was ground-truthed about
     * which of the two roles each of its call sites wants. Registering
     * the name only on the previous fall-through (-1, i.e. "no object of
     * that name") adds the real behaviour without disturbing any call
     * site that currently works. */
    if (valid) {
        int snd = asb_sound_name_register(name);
        if (snd >= 0) { asb_push_int(s, snd); return; }
    }
    asb_push_int(s, -1);
}

static void api_367(asb_script_t *s)   /* [367] FUN_8c0275a4  register_or_get_seq_name_index */
{
    /* DC: pops 1 ref (name) and forwards to FUN_8c0d4c06: linearly
     * scans a `0x40`-byte-stride name table (`_DAT_8c2c1890`-counted)
     * via the confirmed string-compare helper (`FUN_8c0dd3a4`) and,
     * if not already present, `strcpy`s the name into a fresh slot and
     * bumps the count -- a classic "get-or-create string ID" registry,
     * returning the slot index either way. **Confirmed real consumer**:
     * `FUN_8c0d5072` (a sound-system reset function) loops `0` to
     * `_DAT_8c2c1890` calling **`FUN_8c0d4c90(index)`** -- the exact
     * confirmed `.SEQ` Sound-Sequence loader (`docs/formats.md`'s
     * "SEQ — Sound Sequences" section) -- for every registered name,
     * i.e. this API is the real **"register (or look up) a named
     * `.SEQ` sound sequence, returning its load index"** call. The
     * same reset function also touches the confirmed sound-emitter
     * pool (`FUN_8c0d4294`/`FUN_8c0d4b9c`, `API[370]`-family above),
     * confirming this whole area is one cohesive audio subsystem. 38
     * real corpus call sites across 27 scripts. Ground-truthed via
     * FUN_8c0275a4/FUN_8c0d4c06/FUN_8c0d5072/FUN_8c0d4c90. No such
     * `.SEQ` registry exists on this port, so pop the ref and push a
     * placeholder index (already the correct shape -- label-only
     * fix).
     *
     * 2026-07-25: now implemented as a real get-or-create name registry,
     * shared with API[366] (see there). The `.SEQ` loader still does not
     * exist, but the registry is what the sound-emitter family actually
     * needs -- API[372]'s corpus call sites all take their id from here,
     * and the previous constant `0` made every one of them refer to the
     * same nonexistent sound. */
    const char *name = asb_pop_str(s);
    asb_push_int(s, name ? asb_sound_name_register(name) : -1);
}

static void api_368(asb_script_t *s)   /* [368] FUN_8c0275d8  register_sound_emitter_world -- was mislabeled "spawn_npc_at" */
{
    /* CORRECTED 2026-07-25 -- this was NOT an NPC spawn.
     *
     * todo.md Phase 4 recorded an unresolved conflict: the Ghidra trail
     * said "sound emitter", the PC-side implementation said "spawn NPC at
     * (x,y,z)" and empirically produced sane-looking enemy placement. Four
     * independent lines of evidence now settle it as an emitter:
     *
     *  1. FUN_8c0275d8 -> FUN_8c0d4294 writes the identical field set,
     *     into the same 0x5c-stride table, via the same allocation cursor
     *     (`_DAT_8c2c1898`) as API[370]/FUN_8c0d468a -- and API[376]/[377]
     *     (already labelled emitters) write the same fields from a second
     *     cursor into the same table.
     *  2. That table's type byte (+0x3e) is chosen by
     *     `(arg6 == 0 && arg7 == 0) ? (arg8 ? 10 : 9) : (arg8 ? 1 : 2)`,
     *     i.e. two radii deciding 2D vs 3D playback plus a loop flag --
     *     an emitter descriptor, with no NPC field anywhere in the body.
     *  3. The corpus argument shapes are unambiguous. DSO_BARREL.ASB
     *     passes its own object position plus `(1.0, 2000, 5000, 0, 0)`;
     *     LEILA_OFFICE_AS.ASB passes literal world coordinates plus
     *     `(0.35, 200, 500, 1, 0)`. Gain, inner radius, outer radius.
     *  4. Every call site's first argument comes from `CALL_API 366`
     *     applied to a string ref, and the heaviest users are the
     *     per-level `*_AS.ASB` ("ambient sound") scripts.
     *
     * Point 3 also explains why the old spawn code looked plausible:
     * arguments 2/3/4 really are world coordinates -- they are where the
     * *sound* is, not where an enemy is. Enemies placed from them landed
     * in sensible spots because those are sensible spots.
     *
     * Args (source order): sound_id, x, y, z, gain, ref_dist, max_dist,
     * loop, flag. Pop LIFO. */
    int   flag     = asb_pop_int(s);
    int   loop     = asb_pop_int(s);
    float max_dist = asb_pop_float(s);
    float ref_dist = asb_pop_float(s);
    float gain     = asb_pop_float(s);
    float z        = asb_pop_float(s);
    float y        = asb_pop_float(s);
    float x        = asb_pop_float(s);
    int   sound_id = asb_pop_int(s);
    (void)flag;

    asb_emitter_register(s, sound_id, x, y, z, gain, ref_dist, max_dist, loop);
}

static void api_369(asb_script_t *s)   /* [369] FUN_8c027818  reset_sound_emitter_slot -- was mislabeled "set_npc_state" */
{
    /* 2026-07-24, corpus-usage ranking (314 real call sites -- the 5th
     * highest of all 619 APIs): NOT NPC state. FUN_8c027818 pops 1 int
     * (slot handle) and forwards to FUN_8c0d4a32, which operates on
     * the exact same `0x5c`-byte-stride table (base neighborhood
     * `0x8c2c19xx`) API[368]/[370]/[371]/[372]/[376] are already
     * confirmed to use -- the 16-voice priority-based sound-emitter
     * pool (see API[370]'s comment for the full family writeup this
     * project settled on: "confirmed sound/particle-effect emitter
     * registration, NOT object/NPC spawning"). This function is a
     * per-slot reset/stop: checks a "not already stopped" flag byte
     * (`+0x29`), then either marks it pending-stop (`+0x2a`) or, if a
     * 2nd condition holds, clears 2 fade-related u16 fields and flips
     * the pending/stopped byte pair the other way; either way clears
     * an active byte at `+0x2b`, calls a cleanup helper
     * (`FUN_8c09aeb2`) on the slot's linked handle if set, and zeroes
     * several more per-slot fields. Reads as "stop/reset this sound-
     * emitter slot", the natural counterpart to API[368]/[370]-[372]'s
     * registration calls -- adding this API to that already-documented
     * family, not a new discovery of the family itself. Ground-truthed
     * via FUN_8c027818/FUN_8c0d4a32. No such sound-emitter system
     * exists on this port, so the existing single-int-pop shape was
     * already correct -- label-only fix.
     *
     * 2026-07-25: wired. The argument is the handle a preceding
     * registration returned -- LEILA_OFFICE_AS.ASB stores API[368]'s
     * result and hands the same variable straight back here. */
    pos_audio_emitter_stop(asb_pop_int(s));
}

static void api_370(asb_script_t *s)   /* [370] FUN_8c027678  register_sound_emitter_a */
{
    /* DC: forwards into the same fixed-stride (0x5c-byte) rotating slot
     * pool as API[368]/[371]/[372]/[376] -- this whole numbered family is
     * confirmed sound/particle-effect emitter registration (a 16-voice
     * priority-based sound-channel allocator feeding the confirmed
     * FUN_8c02da5c sound-play call), NOT object/NPC spawning as an
     * earlier, unverified pass's "spawn_npc_at"-style guess for API[368]
     * assumed -- see todo.md's "Alert propagation between enemies" row,
     * Follow-ups 6-8, for the full correction history. This entry
     * point's own argument shape (2 ints, 6 floats, 1 int) isn't
     * individually distinguished from its siblings' roles. Ground-
     * truthed via FUN_8c027678. Pop shape/push were already correct.
     *
     * 2026-07-25: role now distinguished and wired. FUN_8c027678 ->
     * FUN_8c0d468a is byte-for-byte the same emitter registration as
     * API[368]'s FUN_8c0d4294, with one addition: it also stores a
     * pointer derived from the *first* argument into +0x4c
     * (`arg1 * 0xc + 0x8c2cd128`), a 12-byte-stride table API[368]
     * leaves at zero -- i.e. this is the "emitter follows entity N"
     * variant. The follow behaviour is not reproduced here (there is no
     * per-frame emitter tick on this port yet, so the source would never
     * move); everything else matches API[368], including the corpus
     * argument shape -- DSO_BARREL.ASB and DSO_FUELPUMP.ASB pass their
     * own object position plus `(1.0, 0, 1000, 0, 0)`, the same nine-
     * value layout API[368] gets three instructions earlier in the very
     * same script.
     *
     * Args (source order): sound_id, x, y, z, gain, ref_dist, max_dist,
     * loop, follow_target. */
    int   follow   = asb_pop_int(s);
    int   loop     = asb_pop_int(s);
    float max_dist = asb_pop_float(s);
    float ref_dist = asb_pop_float(s);
    float gain     = asb_pop_float(s);
    float z        = asb_pop_float(s);
    float y        = asb_pop_float(s);
    float x        = asb_pop_float(s);
    int   sound_id = asb_pop_int(s);
    (void)follow;

    asb_emitter_register(s, sound_id, x, y, z, gain, ref_dist, max_dist, loop);
}

static void api_371(asb_script_t *s)   /* [371] FUN_8c027718  register_sound_emitter_b */
{
    /* DC: same sound-emitter-registration family as API[370] above (see
     * that entry's comment for the full family writeup); this entry's
     * argument shape is 2 ints + 3 floats + 2 ints. Return -1: DC
     * runtime would return the entity handle; on PC the source entities
     * are DC-injected (frame_b low offsets = 0 on PC) so there is
     * nothing to return. -1 prevents callers from using slot 0 (Jack).
     *
     * 2026-07-25: wired. Corpus argument order (LICENCE_A01.ASB, the
     * heaviest user) is `(0, sound_id, gain, 0.0, 0.0, 1, 0)` -- the two
     * zero floats are the inner/outer radii, and both being zero is
     * exactly the condition FUN_8c0d44c0's shared type-byte selector
     * uses to pick the non-positional modes (9/10) over the 3D ones
     * (1/2). So this is the *2D* emitter of the family: same sound-id
     * source (API[366]), no position, constant volume. Its id comes from
     * API[366]; API[372] below is the identical call against API[367]'s
     * separate `.SEQ` name table.
     *
     * Args (source order): flag, sound_id, gain, ref_dist, max_dist,
     * loop, extra. */
    int   extra    = asb_pop_int(s);
    int   loop     = asb_pop_int(s);
    float max_dist = asb_pop_float(s);
    float ref_dist = asb_pop_float(s);
    float gain     = asb_pop_float(s);
    int   sound_id = asb_pop_int(s);
    int   flag     = asb_pop_int(s);
    (void)extra; (void)flag;

    asb_emitter_register(s, sound_id, 0.0f, 0.0f, 0.0f,
                         gain, ref_dist, max_dist, loop);
}

static void api_372(asb_script_t *s)   /* [372] FUN_8c027798  register_sound_emitter_c */
{
    /* DC: pops 2 ints, 3 floats, 2 ints (7 total, in that call order),
     * forwards them to FUN_8c0d4892 — the third of the sound-emitter
     * registration family alongside API[370]/[371] above (all write into
     * the same fixed-stride slot table found across the batch-22
     * investigation). Ground-truthed via FUN_8c027798. Pop the correct
     * shape and push a -1 sentinel, matching API[371]'s established
     * convention (previous stub did neither — same bug class as
     * API[397] etc.).
     *
     * 2026-07-25: wired, identically to API[371]. The only difference
     * the corpus shows is the id source: LICENCE_A02/A03.ASB feed this
     * one from `CALL_API 367` (the `.SEQ` name table) where API[371]'s
     * sites use `CALL_API 366`. Both registries share one name pool on
     * this port, so both resolve the same way. */
    int   extra    = asb_pop_int(s);
    int   loop     = asb_pop_int(s);
    float max_dist = asb_pop_float(s);
    float ref_dist = asb_pop_float(s);
    float gain     = asb_pop_float(s);
    int   sound_id = asb_pop_int(s);
    int   flag     = asb_pop_int(s);
    (void)extra; (void)flag;

    asb_emitter_register(s, sound_id, 0.0f, 0.0f, 0.0f,
                         gain, ref_dist, max_dist, loop);
}

static void api_373(asb_script_t *s)   /* [373] FUN_8c02785e  pop_int_discard2 */
{
    asb_pop_int(s);
}

static void api_374(asb_script_t *s)   /* [374] init_menu_and_level_sfx_banks — FUN_8c02787c -> FUN_8c074160 */
{
    /* DC: FUN_8c02787c is a thin forwarder into FUN_8c074160(void) — the
     * "param_1" in the wrapper's decompile is decompiler noise, the real
     * target takes no argument. FUN_8c074160 first memsets (via
     * FUN_8c124640, a plain byte-fill loop) two sound-bank slot tables,
     * then unconditionally calls FUN_8c0741b8(0x26) — a giant
     * category-indexed dispatcher (1300+ lines) that, per case, allocates
     * a sound-effect group (FUN_8c0d5118) and registers named sound
     * events into its slots (FUN_8c02c58e resolves a name string like
     * "Menu_InputHorizontal"/"Menu_InputOk" to a sound ID, FUN_8c0d5180
     * stores it at a slot) — case 0x26 is the menu-navigation UI SFX bank
     * (InputHorizontal/InputVertical/InputOk/InputCancel). If the current
     * level index DAT_8c150e60 == 5, it additionally calls
     * FUN_8c0741b8(0x2b), which registers the HQ elevator/access-card
     * reader SFX bank (AmcoCardInsert/AmcoCardScan/AmcoAccessLight/
     * AmcoElecBolt2). Net effect: reset + (re)register the always-on menu
     * SFX bank, plus a level-specific SFX bank when entering level 5 (HQ).
     * No VM operand, no return value. Ground-truthed via FUN_8c02787c ->
     * FUN_8c074160 -> FUN_8c124640/FUN_8c0741b8. Correct empty shape
     * already. */
    (void)s;
}

static void api_375(asb_script_t *s)   /* [375] FUN_8c027840  clear_sound_emitter (tentative) */
{
    /* DC: pops 1 int (an emitter slot/handle) and forwards it (twice,
     * to the same param) to FUN_8c0d4b9c, which writes a fixed 3-byte
     * pattern -- (0,0,1) -- into the identical 0x5c-byte-stride sound-
     * emitter slot pool the `register_sound_emitter_a`-`_d` family
     * (API[368]/[370]/[371]/[372]/[376] above) allocates into (same
     * base, `&DAT_8c2c1969`). Cross-checked against the pool's own
     * per-frame tick function (`FUN_8c0d4a32`, address-adjacent):
     * that function only re-initializes a slot when its first byte
     * (`&DAT_8c2c1969`) is 0, and always clears the *third* byte
     * (`&DAT_8c2c196b`, the exact one this API sets to `1`) back to
     * `0` as part of that re-init -- i.e. the 3rd byte reads as a
     * "needs re-init"/dirty flag, and this API is the one setting it.
     * A companion query function (`FUN_8c0d4bdc`) treats bytes 0/1 as
     * an OR'd "is this slot active" pair, both of which this API
     * zeroes. Reads as **the natural stop/cancel counterpart to the
     * register_sound_emitter family** -- "deactivate this emitter slot
     * and flag it for re-initialization" -- rather than a 6th distinct
     * registration variant. 179 real corpus call sites across 45
     * scripts, consistent with routine sound-effect cleanup (e.g. an
     * emitter finishing or being explicitly cancelled). Ground-truthed
     * via FUN_8c027840/FUN_8c0d4b9c/FUN_8c0d4a32/FUN_8c0d4bdc; see
     * API[376] above for the shared pool's registration-side writeup.
     * No sound-emitter system exists on this port, so pop the 1 value
     * to keep the stack balanced (previous stub already did this
     * correctly -- label-only fix).
     *
     * 2026-07-25: wired as the hard release, versus API[369]'s stop. */
    pos_audio_emitter_free(asb_pop_int(s));
}

static void api_376(asb_script_t *s)   /* [376] FUN_8c027894  register_sound_emitter_d */
{
    /* CORRECTED (todo.md's "Alert propagation between enemies" row,
     * Follow-up 7): "npc_move_to_pos" was wrong -- FUN_8c027894 forwards
     * into FUN_8c0d6020, a 4th member of the sound-emitter registration
     * family alongside API[370]/[371]/[372] (a rotating 0x5c-stride slot
     * pool: position, default volume 1.0, a type/priority byte, and the
     * material/effect-id param straight through). No movement-target
     * field exists anywhere in that body. **527 real corpus call sites**
     * -- confirmed 2026-07-22 as the single most-used previously-
     * unlabeled stub in the entire ASB API table, far exceeding even
     * API[49]/[50]'s already-notable ~245 each -- i.e. this whole sound-
     * emitter family (368/370/371/372/376) is genuinely core, load-
     * bearing engine machinery, not a rare or peripheral system. Pop
     * shape (int + 6 floats) unchanged -- still correct, just not
     * "move to".
     *
     * 2026-07-25: wired, and the pop *order* corrected. FUN_8c027894
     * pops six floats and only then the int -- the previous body popped
     * the int first, which balanced the stack but handed every value to
     * the wrong slot. Corpus (ANGELA_F1_AS.ASB) confirms the source
     * order is the same seven-value prefix the rest of the family uses:
     * `(sound_id, x, y, z, 1.0, 0, 5000)`. FUN_8c0d6020 hardcodes type
     * byte 2 -- 3D, non-looping -- and unlike API[368]/[370] it searches
     * for a free slot instead of bumping a cursor, which is what makes
     * it safe as the family's fire-and-forget one-shot.
     *
     * Note it does not push a handle: a one-shot has nothing to stop. */
    float max_dist = asb_pop_float(s);
    float ref_dist = asb_pop_float(s);
    float gain     = asb_pop_float(s);
    float z        = asb_pop_float(s);
    float y        = asb_pop_float(s);
    float x        = asb_pop_float(s);
    int   sound_id = asb_pop_int(s);

    const char *name = asb_sound_name(sound_id);
    if (name)
        pos_audio_emitter_start(name, x, y, z, ref_dist, max_dist, gain,
                                0, (ref_dist != 0.0f || max_dist != 0.0f));
}

static void api_377(asb_script_t *s)   /* [377] FUN_8c02790c  register_sound_emitter_e (tentative) */
{
    /* DC: pops (float, float, int), forwards to FUN_8c0d6698 -- a 6th
     * member of the sound-emitter registration family alongside
     * API[368]/[370]/[371]/[372]/[376] (register_sound_emitter_a-d)
     * and API[375]/clear_sound_emitter, all operating on the identical
     * `0x5c`-byte-stride rotating slot pool (`&DAT_8c2c1969`). Unlike
     * the simpler `_a`-`_d` variants, this one does its own **free-
     * slot search**: starting from a rotating cursor (`_DAT_8c2c18a0`)
     * it scans up to 32 slots ahead for one whose first 2 bytes are
     * both zero, then explicitly calls `FUN_8c0d4b9c` (API[375]'s own
     * target) to pre-clear that slot before claiming it and writing a
     * full set of default fields -- position/value (`uStack_10`),
     * default volume `1.0`, a material/effect-id `short` (from the 3rd
     * popped value), and a hardcoded type/priority tag `9` -- a more
     * robust claim path than the other family members, which appear
     * to write into a caller-specified slot directly rather than
     * scanning for a free one. 111 real corpus call sites across 30
     * scripts. Ground-truthed via FUN_8c02790c/FUN_8c0d6698/
     * FUN_8c0d4b9c; see API[376] above for the shared family writeup.
     * No sound-emitter system exists on this port, so pop the 3 values
     * to keep the stack balanced (previous stub already did this
     * correctly -- label-only fix).
     *
     * 2026-07-25: wired. FUN_8c0d6698 hardcodes type byte 9 -- the
     * non-positional mode -- so this is the 2D one-shot. Corpus
     * (ANGELA_F1_AS.ASB, LICENCE_A01.ASB) always calls it as
     * `(sound_id, 0.0, 1.0)`; the trailing 1.0 is written to the same
     * +0x24 field every other family member defaults to 1.0, i.e. gain.
     * The middle float's target field is not distinguished from its
     * neighbours in the decompile, so it is popped and left unused
     * rather than guessed at. */
    float gain     = asb_pop_float(s);
    float unknown  = asb_pop_float(s);
    int   sound_id = asb_pop_int(s);
    (void)unknown;

    const char *name = asb_sound_name(sound_id);
    if (name)
        pos_audio_emitter_start(name, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                                gain, 0, 0);
}

static void api_378(asb_script_t *s)   /* [378] FUN_8c0290f4  enable_material_sound_set(material, tier) */
{
    /* DC: pops (tier, material) and forwards to FUN_8c076fc4, a trivial
     * one-line indexed-array setter (`table[index] = value`) writing the
     * 13-slot block at 0x8c240168 (memset to 0 by FUN_8c074160/API[374],
     * i.e. cleared per level).
     *
     * RESOLVED 2026-08-11 (todo.md (161)) -- the table this writes is
     * **indexed by the `.ACT` surface material value**, and the readers
     * are the character footstep-bank cases of the sound-group cache
     * (FUN_8c0741b8 group 0x1d = Jack, 0x1e = Angela): each material's
     * walk/jump/crouch sub-banks are registered only if its slot is
     * non-zero, and the value selects the sample tier (1 = the full
     * 7-variant set, 2 = the cheap 2-variant set).
     *
     * The previous comment was right that the adjacency to API[379] is
     * meaningless, and right to leave the table unresolved rather than
     * guess -- FUN_8c076fc4 is the *only* writer, and because the store
     * is indexed, no individual slot has a literal reference anywhere in
     * the image, which is why grepping for consumers found nothing.
     *
     * Corpus (the 456 shipped .ASB files, duplicates included, so one
     * level's call appears once per level): 119 call sites, and every
     * count matches the shipped .ADP files exactly --
     *   (2,1) x68  concrete, full set, every level
     *   (7,2) x28  metal, cheap set        (7,1) x1  metal, full set
     *   (6,2) x16  wood, cheap set         (5,1) x3  water, full set
     *   (11,1) x3  registers the `Lab\LBCold2` looping .SEQ
     *
     * Not wired: this port has no material-keyed footstep system at all
     * (positional_audio.c plays .ADP files directly), so the pop shape
     * was and remains the whole implementation. */
    asb_pop_int(s); asb_pop_int(s);
}


static void api_379(asb_script_t *s)   /* [379] FUN_8c029124  start_timed_channel_transition (tentative) -- was mislabeled "npc_set_anim" */
{
    /* CORRECTED 2026-07-29. "npc_set_anim" was never ground-truthed, and the
     * port implemented the guess: it read the second argument as an animation
     * id, mapped it through a hand-written FAT_* table, and blended the NPC to
     * that clip. The argument is not an animation id.
     *
     * FUN_8c029124 multiplies that second popped value by DAT_8c147b38 -- this
     * project's confirmed per-frame delta-time global -- before use, i.e. it is
     * a DURATION IN FRAMES. The corpus agrees exactly: across all 167 call
     * sites the literal is 10 (x127), 0 (x22), 30 (x12), 1 and 5 (x3 each).
     * `fat_clip_from_anim_id(10)` returned "FAT_RUN", so 127 of 167 sites put
     * the NPC into a run cycle because the blend lasted ten frames.
     *
     * The first popped value is a mode, and the corpus confirms that too: 1
     * (x147) and 2 (x20), the exact pair FUN_8c029124 compares against. It
     * selects between two nearly identical targets, FUN_8c0d6eb4 and
     * FUN_8c0d6f98, which differ only in which field of a 0x5c-byte-stride
     * record they read; when the duration is non-zero it instead calls
     * FUN_8c0d7172, which parks (record, duration, mode) in a 64-entry
     * transition table for something else to step.
     *
     * What that 0x5c table IS remains open. It is not an animation table --
     * no clip name or id reaches it -- and one caller (FUN_8c0acb10) starts an
     * entry, runs the blocking mode loop FUN_8c04efe0, then releases twice via
     * FUN_8c0d4b9c, which reads as playback rather than pose selection. Named
     * tentatively and left unimplemented rather than guessed at a second time.
     *
     * Pop shape (LIFO): mode, duration_frames, level, object handle. */
    (void)asb_pop_int(s);       /* mode: 1 or 2, selects the target function */
    (void)asb_pop_int(s);       /* duration in frames, scaled by delta-time   */
    (void)asb_pop_float(s);     /* level/value carried into the record        */
    (void)asb_pop_int(s);       /* object handle                              */
}

static void api_380(asb_script_t *s)   /* [380] FUN_8c0291ba  ai_set_goal */
{
    asb_pop_int(s);
    asb_pop_int(s);
}

static void api_381(asb_script_t *s)   /* [381] FUN_8c0291f0  set_audio_listener_camera (was mislabeled generic stub) */
{
    (void)s;
    g_audio_listener_mode = 0;
}

static void api_382(asb_script_t *s)   /* [382] FUN_8c029208  set_audio_listener_player (was mislabeled "script_enable") */
{
    (void)s;
    g_audio_listener_mode = 1;
}

static void api_383(asb_script_t *s)   /* [383] FUN_8c029224  set_audio_listener_object */
{
    int handle = asb_pop_int(s);
    g_audio_listener_obj_handle = handle;
    g_audio_listener_mode = 3;
}

static void api_384(asb_script_t *s)   /* [384] FUN_8c02924c  set_audio_listener_position */
{
    float z = asb_pop_float(s);
    float y = asb_pop_float(s);
    float x = asb_pop_float(s);
    g_audio_listener_fixed[0] = x;
    g_audio_listener_fixed[1] = y;
    g_audio_listener_fixed[2] = z;
    g_audio_listener_mode = 2;
}

static void api_385(asb_script_t *s)   /* [385] FUN_8c027954  pop_ref */
{
    asb_pop_ref(s);
}

static void api_386(asb_script_t *s)   /* [386] FUN_8c027970  start_value_interpolation (tentative) */
{
    /* DC: pops (duration_frames, target_value) and forwards to
     * FUN_8c0c8a78(target_value, 0, duration_frames): if `duration==0`,
     * snaps a fixed global value record (`_DAT_8c270b50`/`_54`/`_58`/
     * `fRam8c270b5c` -- current/target/rate/previous-value-shaped
     * fields) directly to `target_value`; otherwise computes a per-
     * frame rate `(target - current) / duration` and stores it,
     * arming a smoothed transition. Reads as a generic "smoothly
     * interpolate some global value toward a target over N frames (or
     * snap instantly if `N==0`)" primitive -- exact purpose of the
     * value itself (a fog distance? a fade level? a generic tween
     * target?) not confirmed; no consumer of `_DAT_8c270b50` was
     * checked this pass. 53 real corpus call sites across 45 scripts.
     * Ground-truthed via FUN_8c027970/FUN_8c0c8a78 (partial). No such
     * interpolation system exists on this port, so pop shape was
     * already correct (label-only fix). */
    asb_pop_int(s);
    asb_pop_float(s);
}

static void api_387(asb_script_t *s)   /* [387] FUN_8c0279a4  push_int_1 */
{
    asb_push_int(s, 1);
}

/* Set by API[388], not read by any other confirmed API in this port —
 * the DC original tracks 4 per-controller-port results, this port has
 * one rumble motor so a single flag stands in for all of them. */
static int g_asb_vibration_available = 0;

static void api_388(asb_script_t *s)   /* [388] FUN_8c0279ba  detect_vibration_devices (was mislabeled "physics_op") */
{
    /* DC: FUN_8c114de4 probes r11_libshinobi_a__pdVibIsReady() across 19
     * Jump Pack expansion-slot IDs (4 controller ports x ~5 IDs each) and
     * caches which slot is ready per port. Nothing physics-related at all.
     * This port has one rumble motor, so it's just an SDL capability check. */
    (void)s;
    g_asb_vibration_available = kmyControllerHasRumble();
}

static void api_389(asb_script_t *s)   /* [389] has_vibration_device(port) -> bool — FUN_8c0279d8 -> FUN_8c115160 */
{
    /* DC: pops 1 int (port 0-3), forwards it to FUN_8c115160, which checks
     * a set of 5 per-port "Jump Pack ready" globals (cached by API[388]'s
     * FUN_8c114de4 probe, one global per expansion-slot ID) and returns
     * 1 if any are set, else 0 — confirmed real member of the rumble
     * cluster together with API[390]/[391] below, whose target functions
     * call r11_libshinobi_a__pdVibMxStart/SetStopTime (libshinobi's Jump
     * Pack / VMU-slot vibration-mixer API). Pushes 1 int result.
     * Ground-truthed via FUN_8c0279d8 -> FUN_8c115160 (todo.md's "Block 2
     * deep pass, batch 20" find, label corrected this session). Pop the
     * value and push a 0 sentinel (previous stub did neither — same bug
     * class as API[397] etc.; the push stays a conservative 0 rather than
     * a real port query since this port models one rumble motor via SDL,
     * not per-slot Jump Pack detection). */
    asb_pop_int(s);
    asb_push_int(s, 0);
}

static void api_390(asb_script_t *s)   /* [390] start_vibration(port, pattern) — FUN_8c027a0c -> FUN_8c115344 */
{
    /* DC: pops 2 ints (pattern, then port — call order is
     * FUN_8c115344(port, pattern), see FUN_8c027a3c below for the paired
     * timed variant), forwards them to FUN_8c115344, which resolves the
     * port to a controller handle (FUN_8c115104) and calls
     * r11_libshinobi_a__pdVibMxStart(handle, {1,1,pattern,0x14,0}) in a
     * retry loop — starts the Jump Pack rumbling with a given pattern
     * byte until API[392]/stop_vibration is called. Same rumble cluster
     * as API[388]/[389]/[391]. No return value. Ground-truthed via
     * FUN_8c027a0c -> FUN_8c115344. Pop the 2 values (previous stub
     * popped nothing — same bug class as API[397] etc.). */
    asb_pop_int(s);
    asb_pop_int(s);
}

static void api_391(asb_script_t *s)   /* [391] start_vibration_timed(port, pattern, stop_time) — FUN_8c027a3c -> FUN_8c1153a8 */
{
    /* DC: pops 3 ints (stop_time, pattern, then port — forwarded as
     * FUN_8c1153a8(port, pattern, stop_time)), which calls
     * r11_libshinobi_a__pdVibMxSetStopTime(handle, stop_time) followed by
     * the same pdVibMxStart(handle, {1,1,pattern,0x14,0}) as API[390] —
     * i.e. this is API[390]'s sibling with an added auto-stop deadline.
     * Same rumble cluster as API[388]/[389]/[390]/[392]. No return value.
     * Ground-truthed via FUN_8c027a3c -> FUN_8c1153a8 -> FUN_8c1152b4/
     * FUN_8c115344. Pop the 3 values (previous stub popped nothing —
     * same bug class as API[397] etc.). */
    asb_pop_int(s);
    asb_pop_int(s);
    asb_pop_int(s);
}

static void api_392(asb_script_t *s)   /* [392] FUN_8c027a78  stop_vibration */
{
    asb_pop_int(s); /* vibration handle/id — this port drives one rumble motor, id unused */
    kmyStopControllerRumble();
}

static void api_393(asb_script_t *s)   /* [393] FUN_8c027aa0  set_vibration_param */
{
    /* DC "Jump Pack" intensity, 0-100 on the original engine's scale.
     * Mapped to a short SDL rumble pulse; 0 stops it outright. */
    int32_t value = asb_pop_int(s);
    if (value <= 0) {
        kmyStopControllerRumble();
    } else {
        if (value > 100) value = 100;
        kmySetControllerRumble(value / 100.0f, 200);
    }
}

static void api_394(asb_script_t *s)   /* [394] FUN_8c027abe  init_vmu_save_icons -- was mislabeled "collision_op" */
{
    /* Real body (FUN_8c116f68) has nothing to do with collision: it's a
     * VMU save-system initializer -- sets save-slot name strings
     * ("GAME OPTIONS", "HEADHUNTER", "Headhunter01"), calls
     * r11_libshinobi_a__buInit (the real VMU/peripheral init SDK call),
     * loads "Headhunter_Texture_Icons_IconJack"/"IconAmu..." textures and
     * bit-packs them into the VMU's native 4bpp icon bitmap format (the
     * nested loops writing `(hi<<4)|lo` nibbles at 32x32 and 56x56 sizes
     * match VMU save-icon dimensions). Ties into the already-documented
     * "real VMU save-file lookup/enumeration function" finding
     * (FUN_8c1732ca) from an earlier systematic sweep -- this is the
     * writer/init side of the same save-game system, not implemented on
     * this port (no VMU emulation exists). No popped args, no pushed
     * return in the decompile -- correctly a true no-op stub already. */
    (void)s;
}

static void api_395(asb_script_t *s)   /* [395] FUN_8c027ae0  service_rumble_requests (tentative) */
{
    /* DC: takes no VM operand — forwards the calling script's own
     * pointer into FUN_8c116ed8, which iterates 8 controller-port slots
     * checking two conditions and, if both hold, runs a 3-function
     * sequence — address-adjacent to the vibration cluster (API[392]/
     * [393]), plausibly a per-frame "service pending rumble requests"
     * poll. Ground-truthed via FUN_8c027ae0 (todo.md's "Block 2 deep
     * pass, batch 21" find). Correct empty shape already. */
    (void)s;
}

static void api_396(asb_script_t *s)   /* [396] FUN_8c027af4  launch_colorcode_puzzle(name, param) -- was mislabeled "pickup_check" */
{
    /* Real body: checks a pair of numbered unlock flags (44/45, via the
     * generic FUN_8c08f980(id, threshold) achievement-counter primitive
     * already documented elsewhere in this file for other numbered-flag
     * checks) and, only if unlocked, calls FUN_8c0a8b7a(name, param) --
     * which loads "AHFDATA_PuzzleColorCode.ahf" and wires up a whole set
     * of "ColorCode*" UI widget handles (ColorCodeColorBar,
     * ColorCodeSwitchLeft/Right, ColorCodeInterface, ColorCodeCursor,
     * etc.) -- i.e. this launches the ColorCode puzzle minigame, part of
     * the already-documented Phase 6 minigame family (Ship/ColorCode/
     * Bankhack/Camera/Safe/Elevator/TenDigit/Punch/Redwood) that needs a
     * whole missing modal-minigame UI framework this port doesn't have.
     * Not implemented; pop_int/pop_ref shape (name, param) confirmed
     * correct from the decompile, push_int(0) means "not launched". */
    asb_pop_int(s);
    asb_pop_ref(s);
    asb_push_int(s, 0);
}

static void api_397(asb_script_t *s)   /* [397] FUN_8c027b54  launch_bankhack_puzzle -- was mislabeled "weapon_op" */
{
    /* Real body (FUN_8c0aa0b8) unconditionally loads "Puzzle_Bankhack"
     * resources (puzzle_bank_box/tunnel/bar, bank_interface) -- the
     * Bankhack minigame launcher, same family/blocker as API[396] above.
     * FUN_8c0aa0b8 takes no popped arguments and returns nothing; the
     * previous stub's `push_int(0); push_int(0);` had no basis in the
     * decompile (an unverified guess from an earlier pass) -- corrected
     * to a true no-op matching the real void, no-arg shape. */
    (void)s;
}

static void api_398(asb_script_t *s)   /* [398] FUN_8c027b70  run_modal_minigame_sub_c (tentative) */
{
    /* DC: takes no VM operand (only the implicit self-script pointer,
     * needed so FUN_8c0aa138 can register/dispatch its own completion
     * event) — the same mode-0xc modal-minigame sub-loop shape as
     * API[400]/[404] below (event ID 0x200 instead of 0x205, no 9-cell
     * array — likely a different, non-grid puzzle/cutscene type),
     * pushes 1 int result. Ground-truthed via FUN_8c027b70. No modal-
     * minigame subsystem exists on this port, so push a 0 sentinel
     * (previous stub pushed nothing — same bug class as API[397] etc.). */
    asb_push_int(s, 0);
}

static void api_399(asb_script_t *s)   /* [399] FUN_8c027b8c  launch_ship_puzzle -- was mislabeled "gadget_op" */
{
    /* Real body (FUN_8c0ab790) loads "Puzzle_Ship" resources (localized
     * per DAT_8c152470, same language global as the other puzzle
     * launchers) -- another confirmed member of the already-documented
     * Phase 6 minigame family (Ship/ColorCode/Bankhack/Camera/Safe/...),
     * not gadget logic. Nothing to do with the previously-investigated-
     * and-declined FUN_8c0ab9a8 steering logic either (that's the ship
     * puzzle's actual interactive gameplay, a level deeper than this
     * launcher). FUN_8c0ab790 takes no popped ASB args and returns
     * nothing -- the previous stub's push_int(0) had no basis in the
     * decompile (the same kind of stack-imbalance guess already found
     * and fixed for API[397]); corrected to a true no-op. */
    (void)s;
}

static void api_400(asb_script_t *s)   /* [400] FUN_8c027bac  run_modal_minigame_sub_e (tentative) */
{
    /* DC: takes no VM operand — the same mode-0xc modal-minigame
     * sub-loop shape as API[398]/[404] (save current mode, switch to
     * mode 0xc, register event 0x205, run until completion, restore
     * mode), pushes 1 int result. Ground-truthed via FUN_8c027bac
     * (todo.md's "Block 2 deep pass, batch 21" find). No modal-minigame
     * subsystem exists on this port, so push a 0 sentinel (previous
     * stub pushed nothing — same bug class as API[397] etc.). */
    asb_push_int(s, 0);
}

static void api_401(asb_script_t *s)   /* [401] FUN_8c027bd0  reset_puzzle_board(value, entity_idx) (tentative) */
{
    /* DC: pops 2 ints (a value + a live-entity-table index), resets a
     * 9-element sub-object array by index into the live-entity table
     * (DAT_8c14b0ac) via FUN_8c0ac5c0 — the same target API[404]'s
     * puzzle sub-loop calls, together reading as a 3x3-grid puzzle
     * board reset (API[401]) + interactive run (API[404]). Ground-
     * truthed via FUN_8c027bd0. No puzzle-board subsystem exists on
     * this port, so pop the 2 values to keep the stack balanced
     * (previous stub popped nothing — same bug class as API[397] etc.). */
    asb_pop_int(s);
    asb_pop_int(s);
}

static void api_402(asb_script_t *s)   /* [402] FUN_8c027c18  launch_camera_safe_puzzle */
{
    /* Completing a trace a prior session left as "untraced": FUN_8c0ac664
     * is a UI widget initializer for TWO puzzle minigames back to back
     * (same family as the already-found ColorCode/Bankhack/Ship/Elevator/
     * TenDigit launchers, all via the confirmed generic widget-creation
     * call FUN_8c09934a) -- first "Puzzle_Camera_camera_interface", then
     * a large "Puzzle_Safe_*" cluster (safe_back/cancel_on/cancel_off/
     * ok_on/ok_off/pinne, cancel_on/off localized per DAT_8c152470 across
     * German/French/Spanish/Italian, plus a 2x9 loop building
     * "safe_circle_%d"/"safe_select_%d" widget names). This is the combo
     * lock / security-camera-bypass puzzle's UI setup, NOT necessarily
     * the same "3x3-grid puzzle board" API[401]/[404]'s comments describe
     * -- that clustering claim wasn't re-verified here, just this
     * function's own actual body. Takes no VM operand, forwards the
     * calling script's own pointer. Correct empty pop/push shape already.
     * No menu/HUD widget system exists on this port, so this stays a
     * no-op. */
    (void)s;
}

static void api_403(asb_script_t *s)   /* [403] FUN_8c027c2c  capture_bg_snapshot (was mislabeled "get_ammo") */
{
    /* Re-read FUN_8c0acb10 in full (2026-07-17, todo.md's "Inventory /
     * gadget wheel" pass): the "mode 0xc" claim in an older pass here
     * was wrong — FUN_8c073eba (called with an opaque id, 0x205 in this
     * case) unconditionally hardcodes FUN_8c073870(0x16) itself; the id
     * argument (0x205 here, 0x200/0x203/0x207 at 3 sibling call sites)
     * is stored to DAT_8c14b5b0 as a "waiting reason" tag, not a mode
     * number, and is unrelated to mode 0xc. What FUN_8c0acb10 actually
     * does: saves the CURRENT mode (DAT_8c25af30 = FUN_8c073980()),
     * switches to 0x16, sets a render target (FUN_8c08e704(0xc)), forces
     * exactly one manual game-tick (FUN_8c04efe0(0)) to render into it,
     * tears the render target back down, then restores the original
     * mode (FUN_8c073870(_DAT_8c25af30)) before returning — i.e. it's a
     * one-frame "capture the current 3D view into an offscreen texture"
     * utility, most likely for a frozen/blurred background behind a
     * menu overlay, and it does NOT itself switch into the item wheel's
     * mode 5 (see the "Inventory / gadget wheel" todo.md entry — mode 5
     * is switched into elsewhere, by an unrelated object-interaction
     * code path, and the connection between the two is not resolved).
     * Ground-truthed via FUN_8c027c2c: takes no VM operand, pushes the
     * confirmed constant 1 (previous stub pushed nothing — same bug
     * class as API[397] etc., fixed here since "always returns 1" is a
     * confirmed fact regardless of the mode-number correction above). */
    asb_push_int(s, 1);
}

static void api_404(asb_script_t *s)   /* [404] FUN_8c027c54  run_puzzle_board(entity_idx) (tentative) */
{
    /* DC: pops 1 int (the puzzle-board index, same as API[401] above),
     * forwards it to FUN_8c0ad0d4 — the interactive sub-loop half of
     * the 3x3-grid puzzle (copies the 9-int board array to/from scratch
     * space around the same mode-0xc/event-0x205 sub-loop shape as
     * API[398]/[400]), pushes 1 int result. Ground-truthed via
     * FUN_8c027c54. No puzzle-board subsystem exists on this port, so
     * pop the value and push a 0 sentinel (previous stub did neither —
     * same bug class as API[397] etc.). */
    asb_pop_int(s);
    asb_push_int(s, 0);
}

static void api_405(asb_script_t *s)   /* [405] FUN_8c027c88  advance_linked_list_cursor(x,y,z) (tentative, low confidence) */
{
    /* DC: pops 3 floats, forwards a computed value to FUN_8c0e724c — a
     * linked-list cursor-advance primitive (DAT_8c151e70), purpose
     * unclear without a named caller. Ground-truthed via FUN_8c027c88.
     * Pop the 3 values (previous stub popped nothing — same bug class
     * as API[397] etc.); FUN_8c0e724c's effect not implemented. */
    asb_pop_float(s);
    asb_pop_float(s);
    asb_pop_float(s);
}

static void api_406(asb_script_t *s)   /* [406] FUN_8c027cc0  trigger_vertex_color_flash_a (tentative) */
{
    /* DC: pops 1 float, forwards it to FUN_8c113154 — one of 2 near-
     * identical ~900-line siblings (with API[407] below) that iterate
     * every active object re-blending each vertex's packed ARGB color
     * toward a target, reading as a global screen/object color-flash
     * effect (e.g. a damage flash), likely different flash colors/
     * triggers per sibling. Ground-truthed via FUN_8c027cc0 (todo.md's
     * "Block 2 deep pass, batch 21" find). No such flash effect exists
     * on this port, so pop the value to keep the stack balanced
     * (previous stub popped nothing — same bug class as API[397] etc.). */
    asb_pop_float(s);
}

static void api_407(asb_script_t *s)   /* [407] FUN_8c027ce8  trigger_vertex_color_flash_b (tentative) */
{
    /* DC: byte-identical shape to API[406] above except it forwards to
     * the sibling FUN_8c113514. Independently re-verified this round
     * (initial partial read of `FUN_8c113514` looked like a different,
     * smaller function — confirmed by reading further that it DOES
     * extract per-vertex packed-ARGB channel bytes (`>>0x18` alpha,
     * `&0xff0000` red, `&0xff00` green, `&0xff` blue) from the same
     * kind of object list and blends them toward the popped target
     * color, matching `API[406]`'s "vertex color flash" framing
     * exactly — the sibling relationship holds). Ground-truthed via
     * FUN_8c027ce8/FUN_8c113514. Pop the value (previous stub already
     * did this correctly — label-only fix). */
    asb_pop_float(s);
}

static void api_408(asb_script_t *s)   /* [408] FUN_8c027d10  start_named_subobject -- was mislabeled "play_named_animation_clip" */
{
    /* DC: pops (name_ref, object_handle). FUN_8c0ca314 does a linear
     * name search over the object's own 0xa4-stride SUB-OBJECT table
     * (count at `obj[1]+0x28`, array at `obj+0x188`, name compared
     * against `entry[0x9c]->[0x134]`) and FUN_8c0cace2 starts the entry
     * it found: sets the running flag `+0x14`, zeroes `+0x18`/`+0x54`/
     * `+0x58`/`+0x5c`, seeds a counter `+0x60 = descriptor[0x88] - 1`.
     * That is a sub-object table, NOT the animation-clip list.
     *
     * **CORRECTED 2026-07-31 (todo.md entry 23).** The mechanism is
     * generic enough that "play a named animation clip" was a plausible
     * reading, and this port had it implemented that way -- searching
     * `obj->anim->clips[]` for the name and starting that clip. The new
     * `tools/api_string_args.py` resolves what scripts actually pass
     * here: **all 57 distinct names across the whole corpus are
     * particle/FX emitters** -- PS_Smoke, PS_Sparks, PS_Glass_Break_1,
     * PS_Acid_Splat_GR, PS_Hitflash_1, DSO_Barrel_Fire_01,
     * fx_bike_smoke_1, Firesmoke_02, Coinpress_FX01, Padlock_Sparks,
     * ... -- with not one character animation among them. They are
     * sub-objects of the composite-object container (FUN_8c0bfd46),
     * matching the PARTICLESYSTEM asset folder.
     *
     * The old implementation was therefore **provably dead**: checked
     * all 57 names against every `PS_*`/`DSO_*`-named `.AOA`/`.AIA` in
     * the assets (6 exist: DSO_BARREL_EXPLOSION, DSO_BOX_WEAPON,
     * DSO_HQ2_WINDOW_EXPLOSION_01, DSO_PLANKA_BLOW, DSO_SHELFBOX,
     * DSO_SHELFBOX_02) -- **zero collisions**, so the clip search could
     * never match and the handler could never act. Removed rather than
     * left in place: it counted as "implemented" in wiring_inventory.py
     * while being incapable of doing anything, and it pointed a future
     * reader at the wrong table. This port has no sub-object/particle
     * emitter system, so pop and return. */
    asb_pop_str(s);
    asb_pop_int(s);
}

static void api_409(asb_script_t *s)   /* [409] FUN_8c027d8c  stop_named_subobject -- was mislabeled "stop_named_animation_clip" */
{
    /* DC: the exact sibling of API[408] above -- same object sub-object
     * table, same name lookup, stopping instead of starting. Same
     * correction applies in full: every name the corpus passes here is
     * a particle/FX emitter, and the previous animation-clip
     * implementation was provably dead (zero name collisions with any
     * real clip). See API[408] for the evidence. Pop and return. */
    asb_pop_str(s);
    asb_pop_int(s);
}

static void api_410(asb_script_t *s)   /* [410] FUN_8c027df4  engage_wheel_physics */
{
    /* DC: pops (wheel_index, bike_obj), indexes a 0xa4-byte-stride
     * per-wheel physics sub-record on the bike object and one-time
     * inits/engages it (guarded by a +0x14==0 check, computes a
     * suspension-compression curve). Ground-truthed via FUN_8c027df4
     * (todo.md's "Block 2 deep pass, batch 22" find). No bike/vehicle
     * system exists on this port, so pop the 2 values to keep the
     * stack balanced (previous stub popped nothing — same bug class as
     * API[397] etc.). */
    asb_pop_int(s);
    asb_pop_int(s);
}

static void api_411(asb_script_t *s)   /* [411] FUN_8c027e34  update_wheel_physics */
{
    /* DC: pops (wheel_index, bike_obj), same per-wheel physics slot as
     * API[410] above but the per-frame update (no init-guard, recomputes
     * a clamped target every call). Ground-truthed via FUN_8c027e34.
     * Pop the 2 values (previous stub popped nothing — same bug class
     * as API[397] etc.). */
    asb_pop_int(s);
    asb_pop_int(s);
}

static void api_412(asb_script_t *s)   /* [412] FUN_8c027e74  init_hud_radar */
{
    /* DC: takes no VM operand — forwards the calling script's own
     * pointer into FUN_8c0b2310, the full HUD radar initializer: spawns
     * 6 named UI widgets (radar_jack player blip, hud_radar_jam
     * jamming/interference indicator, radar_scan sweep effect,
     * hud_radar_text, radar_target enemy/objective blips,
     * radar_location marker) via the standard resource+spawn pattern.
     * Ground-truthed via FUN_8c027e74 (todo.md's "Block 2 deep pass,
     * batch 2" find). No HUD/radar system exists on this port, so
     * there's nothing to spawn — correct empty shape already. */
    (void)s;

    /* 2026-07-25: wired. FUN_8c0b2310 builds its six widgets from the
     * string literals `radar_jack`/`hud_radar_jam`/`radar_scan`/
     * `hud_radar_text`/`radar_target`/`radar_location`, all of which ship
     * as real per-level `TEXTURE\HUD\*.PVR` assets -- so the radar is a
     * composite of shipped sprites and this port uses the same ones. See
     * src/hud_radar.c for what is and is not faithful. */
    hud_radar_init();
}

static void api_413(asb_script_t *s)   /* [413] FUN_8c027e8c  register_enemy_job */
{
    /* DC: pops (key, value), forwards them to FUN_8c0b110c — registers
     * a job/timer/event linked to a specific enemy ID (a growable
     * 40-byte-stride registry, each entry resolved against the enemy
     * record table). Ground-truthed via FUN_8c027e8c (todo.md's "Block
     * 2 deep pass, batch 22" find). No per-enemy job registry exists on
     * this port, so pop the 2 values to keep the stack balanced
     * (previous stub popped nothing — same bug class as API[397] etc.). */
    asb_pop_int(s);
    asb_pop_int(s);
}

static void api_414(asb_script_t *s)   /* [414] FUN_8c027ebc  unregister_enemy_job */
{
    /* DC: pops 1 int (job ID), forwards it to FUN_8c0b1388 — unregisters
     * the API[413] job-registry entry by ID (swap-with-last removal).
     * Ground-truthed via FUN_8c027ebc. Pop the value (previous stub
     * popped nothing — same bug class as API[397] etc.). */
    asb_pop_int(s);
}

static void api_415(asb_script_t *s)   /* [415] FUN_8c027eda  reset_DAT_8c25bf48 -- was mislabeled "vehicle_op" */
{
    /* Real body (FUN_8c0b1424) is a one-line global reset:
     * DAT_8c25bf48 = 0. Takes no real argument (its param_1 is the usual
     * bogus context handle, never used -- FUN_8c0b1424 itself is
     * declared with no parameters at all) and pops nothing. The previous
     * stub's asb_pop_int/asb_pop_ref pair had no basis in the decompile;
     * corrected to a true no-op. DAT_8c25bf48's specific meaning
     * (vehicle-related or otherwise) isn't determined -- it's a
     * different address than the ~18-field engine-state snapshot found
     * for API[096]/[097]/[545], so probably not part of that mechanism,
     * but not traced further than this single assignment. */
    (void)s;
}

static void api_416(asb_script_t *s)   /* [416] FUN_8c027efc  set_radar_state_field (tentative) */
{
    /* DC: pops 1 int, writes it verbatim to `_DAT_8c25ba5c`. Confirmed
     * part of the already-documented `radar_jack`/HUD-radar system
     * (`API[412]`, see the "HUD (health, ammo, radar)" row) --
     * `FUN_8c0b1434`, the radar HUD's own per-level reset function,
     * resets this exact field to `0` alongside the radar blip pool
     * (`API[417]` below) and a fixed 4-entry ARGB color palette
     * (`0xffffff`/`0xffff00`/`0xffff00`/`0xff0000` -- white/yellow/
     * yellow/red, a plausible "friendly/neutral/caution/hostile" blip-
     * color scheme). Exact semantic not individually confirmed (a
     * radar scale/zoom level and a blip-count override are both
     * plausible reads of "single int, reset alongside the blip list");
     * flagged tentative rather than guessed further. 150 real corpus
     * call sites across 78 scripts. Ground-truthed via FUN_8c027efc/
     * FUN_8c0b1378/FUN_8c0b1434; see API[417] below for the shared
     * radar-blip-pool writeup. No radar HUD exists on this port, so
     * pop the value to keep the stack balanced (previous stub already
     * did this correctly -- label-only fix). */
    hud_radar_set_state(asb_pop_int(s));   /* 2026-07-25: wired */
}

static void api_417(asb_script_t *s)   /* [417] FUN_8c027f24  add_radar_blip (tentative) */
{
    /* DC: pops 1 int (object ref) and forwards to FUN_8c0b123e, which
     * appends a new `0x28`-byte record to a `_DAT_8c25bf48`-counted
     * pool -- confirmed part of the same `radar_jack`/HUD-radar system
     * as API[416] above (the pool counter is reset to `0` alongside
     * `_DAT_8c25ba5c` and the radar widget handles in the HUD's own
     * `FUN_8c0b1434` reset function). Each record stores: `+0`=the
     * object's own `+0x1c` field (the confirmed generic accessor
     * `API[176]`/`get_object_field_0x1c` also reads -- plausibly used
     * here as a team/type tag feeding the 4-entry color palette
     * reset alongside this pool), `+8`=the object ref itself, `+0xc`=
     * `1` (an active flag), remaining fields zeroed. Reads as "add
     * this object as a tracked blip on the radar HUD" -- the natural
     * registration call behind the already-documented `radar_target`/
     * `radar_location` widgets. 110 real corpus call sites across 37
     * scripts. Ground-truthed via FUN_8c027f24/FUN_8c0b123e/
     * FUN_8c0b1434; see API[412]'s Follow-up (`todo.md`'s "HUD"
     * row) for the full radar-HUD widget list. No radar HUD exists on
     * this port, so pop the value to keep the stack balanced (previous
     * stub already did this correctly -- label-only fix). */
    asb_pop_int(s);
}

static void api_418(asb_script_t *s)   /* [418] set_radar_floor_indicator -- FUN_8c027f4c -> FUN_8c0b3786 -> FUN_8c1247d4 (strcpy) */
{
    /* CORRECTION (2026-07-22, corpus-usage ranking sweep round 3): the
     * earlier guess here ("notification-text field for the API[413]/
     * [414] job registry") is superseded — the target buffer,
     * `0x8c25bf5c`, is actually part of the already-confirmed
     * `radar_jack` HUD cluster (API[412]/[415]-[417]/[419]-[421]), not
     * the enemy-job registry: the cluster's own reset function
     * (`FUN_8c0b1434`) explicitly `memset`s this exact address to 0 for
     * 10 bytes alongside `_DAT_8c25bf48`/`_DAT_8c25bf50`, and the radar
     * init call (`API[412]`'s `FUN_8c0b2310`) spawns a widget literally
     * named `"hud_radar_text"` whose handle is stored at `_DAT_8c25bf78`
     * — the same cluster. The per-frame radar draw routine
     * (`FUN_8c0b2758`) confirms it's actually rendered: it only draws
     * this buffer (via `Font_EstileSmall`, white, near the radar widget)
     * when `strlen(buf) < 3` — a short (≤2-char) code/number, not a full
     * name. Pops 1 ref (string), `strcpy`s it into the 10-byte buffer.
     * 21 real corpus call sites, 21 different scripts (1 per script).
     * Ground-truthed via FUN_8c027f4c/FUN_8c0b3786/FUN_8c0b1434/
     * FUN_8c0b2758. No radar HUD exists on this port, so pop the ref to
     * keep the stack balanced (previous stub popped nothing — same bug
     * class as API[397] etc.). */
    asb_pop_ref(s);
    /* **Confirmed 2026-07-31 (todo.md entry 24)**, "(tentative)"
     * dropped and now named. The analysis above deduced from
     * FUN_8c0b2758 that this buffer is only drawn when
     * `strlen(buf) < 3` -- "a short (<=2-char) code/number, not a full
     * name". The corpus supplies exactly that: all 21 resolved
     * arguments are `F2` (8), `F1` (3), `B3` (3), `F3` (2), `F4` (2),
     * `B2` (2), `B1` (1) -- **two characters every time**. This is the
     * radar's current-FLOOR indicator, and the same F/B labels appear
     * as API[297]'s map-region names. An independent confirmation of a
     * deduction made purely from the draw code. */
}

static void api_419(asb_script_t *s)   /* [419] FUN_8c027f74  set_radar_state_field_0xbf50 (tentative) */
{
    /* DC: pops 1 int, forwards to FUN_8c0b1858, a plain setter on
     * `_DAT_8c25bf50` -- confirmed part of the same `radar_jack` HUD
     * cluster as `API[416]`/`[417]`/`[420]`/`[421]` above: this exact
     * field is reset to `0` alongside the radar blip pool and widget
     * handles in the HUD's own per-level reset function
     * (`FUN_8c0b1434`). Exact semantic not individually confirmed. 66
     * real corpus call sites across 66 different scripts (1:1).
     * Ground-truthed via FUN_8c027f74/FUN_8c0b1858; see API[412]'s
     * radar-HUD writeup (`todo.md`'s "HUD" row) for the full cluster.
     * No radar HUD exists on this port, so pop shape was already
     * correct (label-only fix). */
    hud_radar_set_mode(asb_pop_int(s));    /* 2026-07-25: wired */
}

static void api_420(asb_script_t *s)   /* [420] FUN_8c027f9c  set_radar_colors */
{
    /* CONFIRMED FROM THE CORPUS 2026-08-15 (todo.md (236)): all 98 call
     * sites push five ARGB words, 94 of them byte-identical --
     * 0x60000000 (black 37%), 0xc0ff0000 (red 75%), 0xc000ff00 (green
     * 75%), 0xe0ffffff (white 87%), 0xc0a0e8a0 (pale green 75%). The
     * four exceptions are exactly LICENCE_A01/AA01/B01/C01, the driving
     * -licence levels, where slot 2 is 0xc0c0c040 (olive) instead of
     * red -- a licence test has no hostiles, which identifies slot 2 as
     * the HOSTILE blip colour from usage rather than from position.
     *
     * DC: pops 5 ints, forwards to FUN_8c0b22e0(uVar5,uVar4,uVar3) --
     * writes `_DAT_8c25ba60`/`_64`/`_78` -- **the exact 3 fields the
     * `radar_jack` HUD's own reset function (`FUN_8c0b1434`, this
     * session's `API[416]`/`[417]` writeup) hardcodes to
     * `0x6030a030`/`0xc0ff9000`/`0xc0a0e8a0` by default** -- unmistakably
     * the radar's color/style constants. This API lets a script
     * override those defaults (only 3 of the 5 popped ints are
     * actually forwarded -- the wrapper pops 5 but the callee only
     * takes 3, a decompiler arg-count mismatch of the same class seen
     * elsewhere this session; which 2 of the 5 are unused wasn't
     * disambiguated). 70 real corpus call sites across 66 scripts.
     * Ground-truthed via FUN_8c027f9c/FUN_8c0b22e0; see `API[412]`'s
     * radar-HUD writeup (`todo.md`'s "HUD" row) for the full cluster.
     * No radar HUD exists on this port, so pop shape was already
     * correct (label-only fix). See API[421] below for a sibling radar
     * parameter setter. */
    /* 2026-07-25: wired. Pops are LIFO, so the first pop is the last
     * pushed. ANGELA_F1.ASB pushes five packed colours. */
    unsigned int c4 = (unsigned int)asb_pop_int(s);
    unsigned int c3 = (unsigned int)asb_pop_int(s);
    unsigned int c2 = (unsigned int)asb_pop_int(s);
    unsigned int c1 = (unsigned int)asb_pop_int(s);
    unsigned int c0 = (unsigned int)asb_pop_int(s);
    hud_radar_set_colors(c0, c1, c2, c3, c4);
}

static void api_421(asb_script_t *s)   /* [421] FUN_8c027ff0  set_radar_display_params(x, y, w, h, rate) */
{
    /* CONFIRMED FROM THE CORPUS 2026-08-15 (todo.md (236), tools/api_num_args.py):
     * all 101 call sites push (462f, 35f, 128f, 128f, <rate>) -- the first
     * four byte-identical everywhere. On 640x480 that is the top-right
     * corner, 128x128, i.e. exactly the geometry src/hud_radar.c already
     * uses (g_x/g_y/g_w/g_h), which was derived independently from the
     * ROM-side reset constants. Two unrelated sources, the same four
     * numbers. The 5th value varies (0.05 in 67 sites, 0.002 in 26, plus
     * 0.03/0.02/0.025) and is a rate, not geometry.
     *
     * Site count below ("70 ... across 66 scripts") is stale -- it is 101
     * sites; see todo.md (235) for why the old numbers undercounted. */
    /* DC: pops 5 floats, forwards to FUN_8c0b1888, which writes
     * `_DAT_8c25ba7c`/`_80`/`_84`/`_88`/`_94` -- the exact fields the
     * `radar_jack` HUD's own reset function (`FUN_8c0b1434`) also
     * initializes (`_DAT_8c25ba80`/`_84`/`_88` from fixed constants
     * `DAT_8c0b1518`/`DAT_8c0b1520`) -- another entry point into the
     * same radar HUD cluster as API[420] above, plausibly scale/
     * rotation/range display parameters (exact per-field roles not
     * individually confirmed; the function does further dense FPU
     * math beyond the plain field writes, not fully traced). 70 real
     * corpus call sites across 66 scripts (identical count to
     * API[420], consistent with the 2 being called as a pair). Ground-
     * truthed via FUN_8c027ff0/FUN_8c0b1888; see API[412]'s radar-HUD
     * writeup for the full cluster. No radar HUD exists on this port,
     * so pop shape was already correct (label-only fix). */
    /* 2026-07-25: wired. ANGELA_F1.ASB calls this as
     * (462, 35, 128, 128, 0.05) -- a 128x128 panel at the top right of the
     * DC's 640x480 screen plus a world->radar scale, which is the only
     * reading of those five numbers that is self-consistent. */
    float scale = asb_pop_float(s);
    float h     = asb_pop_float(s);
    float w     = asb_pop_float(s);
    float y     = asb_pop_float(s);
    float x     = asb_pop_float(s);
    hud_radar_set_params(x, y, w, h, scale);
}

static void api_422(asb_script_t *s)   /* [422] FUN_8c028050  add_radar_named_target (tentative) */
{
    /* DC: pops (int, ref, int, float, float) and forwards to
     * **FUN_8c0b12e8** -- confirmed part of the same `radar_jack` HUD
     * cluster as `API[416]`-`[421]` above: claims a new slot in the
     * `_DAT_8c25bf48`-counted, `0x28`-byte-stride pool that cluster's
     * own reset function (`FUN_8c0b1434`) also zeroes, writing the
     * popped ref/2 ints/2 floats into fields alongside a hardcoded
     * "active" flag (`=1`). Reads as "register a new named target on
     * the radar HUD" -- a 2nd registration path alongside `API[417]`/
     * `add_radar_blip` (which registers by raw object handle rather
     * than an explicit name+position). 37 real corpus call sites
     * across 28 scripts. Ground-truthed via FUN_8c028050/FUN_8c0b12e8;
     * see API[412]'s radar-HUD writeup (`todo.md`'s "HUD" row) for the
     * full cluster. No radar HUD exists on this port, so pop the 5
     * values to keep the stack balanced (previous stub already did
     * this correctly -- label-only fix). */
    asb_pop_int(s); asb_pop_ref(s); asb_pop_int(s);
    asb_pop_float(s); asb_pop_float(s);
}

static void api_423(asb_script_t *s)   /* [423] FUN_8c0280ac  activate_trigger */
{
    /* DC: pops 1 int (trigger_id), forwards it to FUN_8c114abc —
     * activates a named trigger: sets an enabled-flag array entry and
     * records a timestamp, broadcasting value 0 to every matching
     * object via the generic named-trigger broadcast system (scans the
     * active-object list and a scene-entity list for a matching
     * +0xec linked-trigger field). Ground-truthed via FUN_8c0280ac
     * (todo.md's "Block 2 deep pass, batch 22" find). No trigger system
     * exists on this port, so pop the value to keep the stack balanced
     * (previous stub popped nothing — same bug class as API[397] etc.).
     *
     * BLOCKER RETRACTED 2026-08-20 (todo.md (282)): "No trigger system
     * exists on this port" is false -- API[480] registers zones into
     * g_asb_trigger_zones[] and game_main.c dispatches enter/exit events
     * against them every frame. This API activates a trigger by id, which
     * that table can express. Only 4 corpus call sites across 3 scripts,
     * so low priority. Not done in this pass -- recorded, not
     * implemented.
     *
     * THAT RETRACTION WAS ITSELF HALF WRONG, corrected 2026-08-20 in the same
     * session. g_asb_trigger_zones[] is API[480]'s labelled-AABB table, tested
     * against the camera each frame -- a different mechanism from this one,
     * which is a 100-slot numbered array objects subscribe to through a link
     * field (`[obj+0x4c]+0xec`) this port does not model. So the original
     * "no trigger system exists" was closer to right than the retraction was:
     * the array is portable, the delivery is not.
     *
     * IMPLEMENTED to the extent it can be: the enable flag and the activation
     * timestamp are exact (see the g_asb_trigger_enabled block above), the
     * broadcast to subscribed objects is absent. */
    asb_trigger_set(asb_pop_int(s), 1);
}

static void api_424(asb_script_t *s)   /* [424] FUN_8c0280d4  broadcast_trigger */
{
    /* DC: pops (trigger_id, value), forwards them to FUN_8c114b42 — the
     * general form of the same named-trigger broadcast as API[423]
     * above, with a script-supplied value instead of the fixed 0.
     * Ground-truthed via FUN_8c0280d4. Pop the 2 values (previous stub
     * popped nothing — same bug class as API[397] etc.).
     *
     * 2026-08-20: still a pop-only handler, and now for a stated reason rather
     * than for want of investigation. Unlike API[423]/[425] this call touches
     * neither the enable array nor the timestamps -- it is *purely* the
     * broadcast, and the broadcast is the half that has no equivalent here
     * (FUN_8c114b42 reaches objects by a link field on a sub-object type this
     * port does not model). Note also that the DC subtracts 10 from the value
     * before delivering it, since FUN_8c114b42's callers pass a biased code;
     * recorded so a later implementer does not deliver the raw value. */
    asb_pop_int(s);
    asb_pop_int(s);
}

static void api_425(asb_script_t *s)   /* [425] FUN_8c028104  deactivate_trigger */
{
    /* DC: pops 1 int (trigger_id), forwards it to FUN_8c05606c then
     * FUN_8c114af4 — clears the API[423] enabled-flag array entry
     * (deactivate). Ground-truthed via FUN_8c028104. Pop the value
     * (previous stub popped nothing — same bug class as API[397] etc.).
     *
     * IMPLEMENTED 2026-08-20 with API[423]. FUN_8c114af4 clears the flag and
     * deliberately does NOT touch the timestamp -- so a deactivated trigger
     * still remembers when it last fired, which is why the two arrays are
     * separate in the first place. Transcribed as found. */
    asb_trigger_set(asb_pop_int(s), 0);
}

static void api_426(asb_script_t *s)   /* [426] FUN_8c028138  sleep_frames */
{
    /* Confirmed 2026-07-31, previously an uncited assertion. FUN_8c028138
     * pops N and calls FUN_8c073a3a(N), which sets `_DAT_8c238860 = 0`
     * (counter) and `_DAT_8c238864 = N` (limit), saves the current game
     * mode via FUN_8c073980, switches to mode 0x11 with FUN_8c073870, runs
     * FUN_8c04efe0(0) -- the real main-loop body -- and restores the mode.
     * Mode 0x11's update hook is 0x8c073a06 in the mode table at
     * DAT_8c14b4a8 (12-byte entries: flags, update, render), and it is four
     * instructions long:
     *
     *     counter = *0x8c238860 + 1; *0x8c238860 = counter;
     *     return (counter >= *0x8c238864) ? 0 : 1;     // 0 ends the loop
     *
     * So: run the game for N frames, then continue. The table lookup checks
     * out against its neighbour -- mode 0x12's hook is 0x8c073b10, exactly
     * the LAB_8c073b10 that FUN_8c073a7c (the modal message box) installs.
     *
     * One faithful difference: the DC blocks inline, freezing every other
     * script for those N frames; this port yields only the calling script
     * via asb_script_t::sleep_remaining (checked in asb_vm.c). Equivalent
     * for the calling script, more permissive for the rest. 275 call
     * sites. */
    int32_t n = asb_pop_int(s);
    if (n > 0) s->sleep_remaining = n;
}

static void api_427(asb_script_t *s)   /* [427] FUN_8c028160  check_toggle_puzzle_solved (tentative) */
{
    /* DC: takes no VM operand — forwards the calling script's own
     * pointer into FUN_8c09b9fc, which returns `DAT_8c15143c == 0x96f9`
     * — a composite game-state condition check. Traced the accumulator
     * itself this round (`FUN_8c09b758`, `DAT_8c15143c`'s only `+=`
     * writer): for a `(x, y)` cell pair it computes a signed power-of-2
     * bit value (`1 << (y*4+x)`, negated if a per-cell state read via
     * `FUN_8c09b7ae` is nonzero) and adds it into the running total —
     * classic bitmask-toggle-puzzle checksum shape (a 4-wide grid of
     * on/off cells, each contributing ±2^index to a total that must hit
     * an exact magic value to "solve"). `DAT_8c15143c` is separately
     * reset to `0` (`FUN_8c09b7a4`) and can be force-set from
     * `_DAT_8c2d0394` (`FUN_8c0dcb04`, unexamined). Individual cell/
     * flag meanings not traced — flagged tentative on that basis, but
     * the checksum-puzzle framing itself is solid. 2 real corpus call
     * sites (`S27_HQ_2_AS.ASB`/`S27_HQ_3_AS.ASB`). Ground-truthed via
     * FUN_8c028160/FUN_8c09b9fc/FUN_8c09b758 (todo.md's "Block 2 deep
     * pass, batch 22" find, extended this round). That flag accumulator
     * isn't modeled on this port, so push a 0 sentinel (previous stub
     * already did this correctly — label-only fix). */
    asb_push_int(s, 0);
}

static void api_428(asb_script_t *s)   /* [428] parse_int_string(str_ref) -> int — FUN_8c028188 -> FUN_8c1248e0 */
{
    /* DC: pops 1 ref (str_ref), forwards it to FUN_8c1248e0 as
     * `FUN_8c1248e0(str_ref, NULL, 0)` — this is a from-scratch
     * reimplementation of the C standard library's **`strtol`**: skips
     * leading whitespace, handles an optional `+`/`-` sign, auto-detects
     * base from a `0x`/`0` prefix (base argument `0`), accumulates
     * digits with overflow detection (clamping to `INT_MIN`/`INT_MAX`
     * and setting an errno-style global, `_DAT_8c30fa50`, on overflow),
     * and optionally consumes a trailing `u`/`l`/`ul`/`lu` integer-
     * literal suffix. A generic string-to-integer parser, not a game-
     * specific system — likely used to parse numeric values out of
     * script/config text. Pushes 1 int result. Ground-truthed via
     * FUN_8c028188 -> FUN_8c1248e0. Pop the ref and push a 0 sentinel
     * (previous stub did neither — same bug class as API[397] etc.). */
    asb_pop_ref(s);
    asb_push_int(s, 0);
}

static void api_429(asb_script_t *s)   /* [429] FUN_8c0281c0  play_placeholder_cutscene(name, id, frames, ...) */
{
    /* CORRECTED 2026-08-07: was "show_modal_dialog". It is a modal mode
     * switch, but what it shows is a DEVELOPER STAND-IN FOR A CUTSCENE
     * THAT WAS NEVER PRODUCED. FUN_8c073bf6 (the mode-0x12 per-frame
     * handler) draws exactly five centred lines via
     * FUN_8c0e9168(font="Font_EstileSmall", x=320, y, colour, text):
     *
     *      y=110  *UNFINISHED CUTSCENE*        colour 0xff3f8bc9
     *      y=170  <the name this API was given>
     *      y=240  PUSH CANCEL TO ABORT
     *      y=260  OR
     *      y=280  WAIT!!!
     *
     * FUN_8c073a7c is the setup: sprintf the name into 0x8c23875c via
     * "%s", reset the step counter DAT_8c238860, register FUN_8c073b10
     * as the per-frame callback (DAT_8c14b490), enter game mode 0x12.
     * The callback increments the counter, fires ASB event 0x14 at BOTH
     * the -2 (director) and -1 (logic) slot, then polls virtual key 6 —
     * the cancel button — to abort early.
     *
     * Three real corpus call sites, all in shipped scripts, with their
     * placeholder captions: S48_HQ_1 "Fuse box", S48_HQ_2 "JACK PULL THE
     * SWITCH" and "YOU TURN ON THE POWER".
     *
     * The placeholder deliberately mirrors the real cutscene player
     * (API[433], game mode 0x17) — same event 0x14, same step counter —
     * so a script cannot tell the stand-in from the real thing.
     *
     * Retained for the record: */
    /* DC: pops 1 ref + 4 ints, forwards them to FUN_8c073a7c — the same
     * "save mode -> switch mode -> run blocking sub-loop -> restore
     * mode" shape as the batch-21 puzzle framework, but mode 0x12
     * instead of 0xc, storing the ref (likely a text/template ID) and 3
     * ints (plausibly button count/default/timeout) — reads as a modal
     * dialog/message-box display. Ground-truthed via FUN_8c0281c0
     * (todo.md's "Block 2 deep pass, batch 22" find). No modal-dialog
     * subsystem exists on this port, so pop the 5 values to keep the
     * stack balanced (previous stub popped nothing — same bug class as
     * API[397] etc.). */
    asb_pop_ref(s);
    asb_pop_int(s); asb_pop_int(s); asb_pop_int(s); asb_pop_int(s);
}

static void api_430(asb_script_t *s)   /* [430] FUN_8c028218  load_cutscene_acm */
{
    /* DC: pops (path_ref, name_ref), calls FUN_8c049c4c(name, path) --
     * the real loader for a brand-new file format found this session,
     * "HeadHunter\CutScenes\<name>.acm" (magic "AMCT", chunk-based
     * container, up to 17 known chunk types, real files confirmed
     * byte-verified, e.g. assets/S22_GS/CUTSCENES/GAS_CUT03.ACM) --
     * pushes the resolved handle. See docs/formats.md's new "ACM --
     * CutScenes" section for the container layout as currently
     * understood (magic + per-chunk tag/sub-type dispatch; only the
     * first couple of chunk-record shapes read in any detail so far).
     * Exactly 36 real corpus call sites match the exactly 36 real
     * .ACM files in the asset dump, 1:1 -- strong confirmation this is
     * the real load entry point, not a coincidental match. No in-engine
     * scripted-cutscene system exists on this port (cutscene playback
     * here means the separate, unrelated pre-rendered .4XM movies), so
     * push a null handle. Ground-truthed via FUN_8c028218/FUN_8c049c4c. */
    asb_pop_ref(s);
    asb_pop_ref(s);
    asb_push_ref(s, NULL);
}

static void api_431(asb_script_t *s)   /* [431] resolve_cutscene_actors (tentative, corrected) — FUN_8c028258 */
{
    /* CORRECTION (2026-07-22, corpus-usage ranking sweep round 3): the
     * earlier "consumer of the per-room spawn-request queue" framing was
     * a stale guess predating this project's own `.ACM` cutscene-format
     * discovery (`API[430]`/`load_cutscene_acm`, `docs/formats.md`'s
     * "ACM — CutScenes" section) -- re-traced FUN_8c04a6d4 fully and
     * it's actually the **`.ACM` actor/target-resolution "commit" step**:
     * `_DAT_8c20c48c` (the loop bound the old guess called a "room
     * count") is the same loaded-cutscene-definitions counter
     * `API[430]`'s own loader (`FUN_8c049c4c`) increments per file; the 2
     * queues this function drains (`_DAT_8c20cc64`/`0x8c20cc68`, via
     * `FUN_8c070bd0`) are the exact queues that loader pushes each
     * track's unresolved actor reference into. For each queued entry,
     * this function resolves a "target selector" tag to a concrete
     * object pointer: `1`=the confirmed currently-possessed player
     * object (`_DAT_8c2e1a38`, `API[241]`'s target); `2`=a named live
     * enemy instance (linear scan of the confirmed enemy table
     * `DAT_8c14b0bc`, erroring `"Enemy name not found: >"` on a miss);
     * `3`=a named object *type* (the confirmed `_DAT_8c24dab8`
     * descriptor table); `4`=a named placed "World Object" instance,
     * erroring `"Error! World Object doesn't exist in world:"` on a
     * miss and allocating a per-object animation-clip buffer sized from
     * the object's own clip count. An unrecognized selector value hits a
     * 5th, generic error path: `"Error in queue:unsupported object
     * passed(corrupt file or old headhunter)"` -- confirming the whole
     * mechanism really is a queue-based deferred resolver (matching the
     * string's own wording), just for cutscene actors, not room spawns.
     * 13 real corpus call sites, e.g. `ANGELA_F1_AS.ASB`. Ground-truthed
     * via FUN_8c028258/FUN_8c04a6d4/FUN_8c049c4c. "No such system exists
     * on this port" is still accurate (no `.ACM` cutscene sequencer is
     * wired up here either), so the correct empty shape is unaffected --
     * only the reasoning is corrected. */
    (void)s;
}

static void api_432(asb_script_t *s)   /* [432] FUN_8c02826c  cutscene_prepare(handle) */
{
    /* CORRECTED 2026-08-07: was "env_object_op", a name with no stated
     * evidence. It pops one handle and calls FUN_8c04b310 — the exact
     * call API[433]'s FUN_8c04b1bc makes on its own argument whenever
     * the handle differs from the one currently installed. So this is
     * the bind/rewind step of the cutscene trio, and the corpus agrees:
     * handlers call 432(handle) immediately followed by 433(handle).
     * FUN_8c04b310's body is not traced, so "prepare" names a role, not
     * what it does inside. */
    asb_pop_int(s);
}

static void api_433(asb_script_t *s)   /* [433] FUN_8c028298  play_cutscene(handle) — blocking */
{
    /* CORRECTED 2026-08-07: was "enter_room_or_zone (tentative)". The
     * comment below was right to hedge, and it even spotted the 25/30
     * constant as "cutscene-aware timing" — that instinct was correct
     * and the label was not. FUN_8c04b1bc enters game mode 0x17 and
     * runs FUN_8c04efe0(0), i.e. a blocking modal loop, after storing
     * the record as _DAT_8c20cc60. The mode-0x17 loop — FUN_8c04b51c, a
     * function Ghidra never created, found by prologue scan — fires ASB
     * event 0x14 every step at BOTH the -2 and -1 slot, with the step
     * counter DAT_8c238860 as arg1.
     *
     * That is the same event and the same counter API[429]'s
     * "*UNFINISHED CUTSCENE*" placeholder emits from mode 0x12; the
     * stand-in was built to be indistinguishable from this. The trio:
     * API[430] loads a cutscene by prefix+name (FUN_8c049c4c, the known
     * .ACM entry point) and pushes the handle, API[432] binds it,
     * API[433] plays it.
     *
     * The 25 vs 30 constant is the PAL/NTSC flag DAT_8c149f5c — the same
     * flag that picks 50 vs 60 frames elsewhere, a second independent
     * confirmation of its meaning.
     *
     * Retained for the record: */
    /* DC: pops 1 int (a room/zone record pointer) and forwards to
     * FUN_8c04b1bc: if the record isn't already the current one
     * (`_DAT_8c20ccd4`), calls `FUN_8c04b310` (an exit/cleanup step on
     * the previous one, not traced); if a field (`+0x2c`) is unset,
     * triggers a real screen fade via the confirmed `FUN_8c070114`
     * (`API[4]`/`[5]`'s target above) with fixed duration constants;
     * picks a cutscene-aware timing constant (`0x19`=25 vs `0x1e`=30
     * frames, gated on the confirmed `DAT_8c149f5c` flag); and finally
     * sets `_DAT_8c20cc60 = record` (a "current room/zone" global) and
     * resets the record's own leading field. Reads as "enter/activate
     * this room or zone" -- a scene-transition trigger with a real
     * fade effect, plausibly the script-facing entry point into the
     * already-documented room/zone system (`todo.md`'s comment block
     * above `API[563]`). Exact identity of `param_1`'s record type
     * (a room? a zone/portal cell?) not independently confirmed this
     * pass. 37 real corpus call sites across 13 scripts. Ground-
     * truthed via FUN_8c028298/FUN_8c04b1bc/FUN_8c070114 (partial). No
     * such room/zone system exists on this port, so pop shape was
     * already correct (label-only fix). */
    asb_pop_int(s);
}

static void api_434(asb_script_t *s)   /* [434] FUN_8c0282c0  resolve_acm_world_object(unused) (tentative) */
{
    /* DC: pops 1 int, forwards to FUN_8c04bd68 — a 3rd entry point into
     * the confirmed `.ACM` cutscene actor-resolution system (`API[430]`/
     * `[431]`): scans the SAME queue `API[431]`'s comment already
     * documents (entries whose `+0xc` type field `==4`, the "named
     * placed world-object instance" branch), resolves the name via
     * `FUN_8c056848`, and — on lookup failure — emits the exact same
     * verbatim error string `API[431]`'s writeup already recovered
     * (`"Error! World Object doesn't exist in world:"`). On success,
     * clears 2 fields (`+0x1e5`/`+0x1e7`) on the resolved object — the
     * same byte offsets this project's boss-encounter writeup ground-
     * truthed as death-state fields (`obj+0x1e5`), here reset to 0 on a
     * freshly-resolved cutscene actor (plausibly "un-kill" it for the
     * cutscene, or just a generic state-reset applied to every resolved
     * actor). 1 real corpus call site (`HIGHPOLY.ASB`). Ground-truthed
     * via FUN_8c0282c0/FUN_8c04bd68 (cross-referenced against the
     * already-confirmed `API[431]` writeup). No such cutscene actor
     * system exists on this port, so pop the value (previous stub
     * already did this correctly — label-only fix). */
    asb_pop_int(s);
}

static void api_435(asb_script_t *s)   /* [435] FUN_8c0282e8  pop_int_discard_2 (confirmed) */
{
    /* DC: pops 1 int, forwards it to FUN_8c04be24 — confirmed a genuine
     * no-op internally (does nothing with the value), but the pop
     * itself is still real and must happen to keep the VM stack
     * balanced. Ground-truthed via FUN_8c0282e8 (todo.md's "Block 2
     * deep pass, batch 22" find). Previous stub popped nothing — same
     * bug class as API[397] etc. */
    asb_pop_int(s);
}

static void api_436(asb_script_t *s)   /* [436] FUN_8c028306  trigger_game_over -- was mislabeled "camera_reset" */
{
    /* DC: takes no VM operand — forwards the calling script's own
     * pointer into FUN_8c073190(0, self). String-verified via its own
     * target: sets up state matching the s_GameOverGM_8c138790 string
     * and touches level-transition-shaped fields (+0x184/+0x194/+0x80/
     * +0x84) — this is a "trigger Game Over" call, not a camera reset.
     * Ground-truthed via FUN_8c028306 (todo.md's "Block 2 deep pass,
     * batch 1" find).
     *
     * PARTLY IMPLEMENTED 2026-08-19 (todo.md (258)).  "No game-over flow
     * is wired up on this port, so there's nothing to trigger" was
     * written before the game-mode register existed.  Reading
     * FUN_8c073190 shows the trigger IS a mode change, and a very
     * specific one:
     *
     *     _DAT_8c238748 = FUN_8c073980();   // save the current mode
     *     FUN_8c073870(0x1c);               // enter mode 28
     *
     * Mode 28 is inside the 26..30 band `game_mode.h` records as
     * engine-entered-only -- no script ever sets it directly, which fits
     * a game-over state entered from code.  Both halves are reproduced
     * here.  Everything else FUN_8c073190 does (fading via FUN_8c09fe68,
     * the +0x184/+0x194/+0x80 fields on the calling script's own object,
     * the 0x84 flag-bank guard) still has no equivalent here. */
    (void)s;
    g_game_over_saved_mode = game_mode_get();
    game_mode_set(0x1c);
    fprintf(stderr, "[asb] trigger_game_over: mode %d -> 28\n", g_game_over_saved_mode);
}

static void api_437(asb_script_t *s)   /* [437] FUN_8c028328  noop_437 (confirmed) */
{
    /* DC: confirmed genuine no-op (empty function body, no params).
     * Ground-truthed via FUN_8c028328 — correct shape already. */
    (void)s;
}

static void api_438(asb_script_t *s)   /* [438] FUN_8c028332  play_cutscene_4xm(name) (corrected from generic "cutscene_op") */
{
    /* DC: pops a name ref, resolves it via FUN_8c0dc162, forwards to the
     * confirmed native .4XM movie-player entry point FUN_8c09e904 -- builds
     * "Scene<name>.4xm", sets scene-transition mode 4, locks vsync timing
     * (kmSetWaitVsyncCount), then drives the real FUN_8c11eXXX decode-loop
     * cluster (open/setup/per-frame-loop/cleanup/close), including a
     * confirmed G2-bus audio upload to AICA sound RAM mid-playback
     * (FUN_8c122784 == the real acG2Write SDK routine, embedded diagnostic
     * strings match exactly). Ties directly to the already-confirmed
     * project-wide finding that cutscenes are real RIFF .4XM files,
     * fully decodable via stock FFmpeg (see docs/formats.md's MOVIES
     * section) -- this closes the "what native code actually plays them"
     * half of that investigation. Not implemented here: real .4XM
     * playback needs a libavformat/libavcodec (or shelled-out ffmpeg)
     * integration, a bigger feature than a single API stub -- stays a
     * no-op pop until that lands. */
    asb_pop_ref(s);  /* pop_ref (cutscene name ptr), no push */
}

static void api_439(asb_script_t *s)   /* [439] FUN_8c028504  activate_named_hud_gauge(mode, x, y, label) -- was "set_hud_layout_mode" */
{
    /* REFINED 2026-07-31. The mode dispatch below was right; what the
     * old signature "(mode, ...)" hid is that the popped ref is a
     * **displayed gauge label** and the two ints are its **screen
     * coordinates**. Full argument order, from FUN_8c028504's own pop
     * sequence (ref, then 3 ints) forwarded as FUN_8c07cca0(i3, i2, i1,
     * ref) -- i.e. scripts push mode, x, y, label in that order.
     *
     * All three activators (FUN_8c07d010 / FUN_8c07d138 / FUN_8c07d0a4)
     * have one shape: enable flag = 1, `(float)x`, `(float)y`, then
     * `FUN_8c1247d4(<buffer>, label)` -- the confirmed strcpy. Their
     * targets are a **0x54-stride array of gauge records** at
     * 0x8c24378c, label buffer at +0x1c:
     *
     *     record[0] @ 0x8c24378c   label 0x8c2437a8   <- mode 0, and 2
     *     record[1] @ 0x8c2437e0   label 0x8c2437fc   <- mode 1, and 2
     *     record[2] @ 0x8c243834   label 0x8c243850   <- mode 3
     *
     * **record[1]'s label buffer is API[443]'s buffer.** API[443]
     * strcpys into 0x8c2437fc, and FUN_8c07d808 -- the `hud_ah` HP-gauge
     * draw function -- renders it via Font_EstileSmall. Two independent
     * APIs writing one buffer, arrived at from opposite directions.
     *
     * The corpus supplies all 4 call sites, and they line up:
     *
     *     mode 1, (421,403), 'JACK WADE'    HEADHUNTER.ASB
     *     mode 0, ( 30, 40), 'GREYWOLF'     S28_30_HQ_4_AS.ASB
     *     mode 0, ( 30, 40), 'SAFETY DOOR'  S41_46_BANK.ASB
     *     mode 3, ( 30, 40), 'SAFETY DOOR'  S41_46_BANK.ASB
     *
     * Mode 1 + 'JACK WADE' lands in exactly the buffer API[443] fills
     * with 'Jack Wade' at 44/44 sites -- the player HP bar, confirmed
     * twice over. And 'GREYWOLF' (a character) going to record[0] is
     * the first *direct* evidence for the boss-gauge reading the note
     * below could only infer: record[0] is precisely the extra record
     * mode 2 activates alongside the HP one.
     *
     * Stated honestly: record[0] is not exclusively a boss gauge. The
     * bank level sends the same 'SAFETY DOOR' label to record[0] once
     * and record[2] once, so these are general named/positioned gauges
     * -- objective progress as readily as an opponent's health.
     *
     * Ground-truthed via FUN_8c028504/FUN_8c07cca0/FUN_8c07d010/
     * FUN_8c07d138/FUN_8c07d0a4. Original trace, unchanged:
     *
     * DC: pops 1 ref + 3 ints, forwards them to FUN_8c07cca0 — the
     * confirmed HUD-layout mode dispatcher (0-3). Mode 1 builds the main
     * gameplay HUD (IndicatorItem, hud_ammo, hud_ah, infinite-ammo
     * indicator). **Mode 2 is a real, distinct HUD variant** (found
     * 2026-07-17, see todo.md's "HUD" row): hud_weapon + hud_ammo widgets
     * PLUS a generic gauge slot 0 activation (FUN_8c07d010) -- notably
     * NOT hud_ah, i.e. the player's own HP bar is swapped out. Slot 0 is
     * the same gauge the newly-found "Ramirez's Spiders" boss-encounter
     * director (FUN_8c0b3f6c/API[590]) drives every frame via
     * FUN_8c07e598 -- strong evidence mode 2 is a dedicated "boss fight"
     * HUD layout that shows a boss health bar instead of the player's.
     * Mode 0/3 just activate gauge slots 0/3 alone (no widget spawn),
     * slot 3's purpose unidentified. Ground-truthed via FUN_8c028504
     * (todo.md's "Block 2 deep pass, batch 8" find). No HUD system
     * exists on this port, so pop the 4 values to keep the stack
     * balanced (previous stub popped nothing — same bug class as
     * API[397] etc.). */
    asb_pop_ref(s);             /* label, strcpy'd into record +0x1c */
    asb_pop_int(s);             /* y -> record +0x8 (as float)       */
    asb_pop_int(s);             /* x -> record +0x4 (as float)       */
    asb_pop_int(s);             /* mode: which record, which widgets */
}

static void api_440(asb_script_t *s)   /* [440] set_hud_gauge_state_normal (tentative) — FUN_8c02854c -> FUN_8c07cac4 (now traced) */
{
    /* DC: pops 2 ints (mode, value), forwards to FUN_8c07cac4 (previously
     * untraced) -- a mode(0/1/2/3)-selected dispatch choosing among
     * gauge-slot globals `_DAT_8c24378c`/`_DAT_8c2437e0`/`DAT_8c243834`
     * (or "both" for mode 2), then calling FUN_8c07cb60 on the selected
     * slot(s): `slot+0x40=2` (a state enum), and when mode==2 additionally
     * `slot+0x3c=2`, `slot+0xc=1.0f`, `slot+0x10=0`. These slots belong
     * to the already-confirmed 3-slot HUD-gauge system (`hud_ah`/
     * `hud_ammo`/`hud_weapon`, `API[439]`/`[443]`, drawn by
     * `FUN_8c07d808` etc.). API[441] below is the byte-identical sibling
     * dispatch writing state `3` instead of `2` -- reads as this API
     * setting a gauge to its "normal" display state (scale field
     * `+0xc=1.0`), with API[441] flagging a "critical/collapsed" state
     * (`+0xc=0`) instead. Not confirmed by any string evidence. Ground-
     * truthed via FUN_8c02854c/FUN_8c07cac4/FUN_8c07cb60; see API[441]
     * below for the paired sibling. No HUD-gauge-state system exists on
     * this port, so pop the 2 values to keep the stack balanced
     * (previous stub popped nothing — same bug class as API[397] etc.). */
    asb_pop_int(s);
    asb_pop_int(s);
}

static void api_441(asb_script_t *s)   /* [441] set_hud_gauge_state_critical (tentative) — FUN_8c02857c -> FUN_8c07cba8 (now traced) */
{
    /* DC: pops 3 ints, forwards to FUN_8c07cba8 (previously untraced) --
     * byte-identical mode(0/1/2/3)-selected dispatch shape to API[440]'s
     * FUN_8c07cac4 above (same 3 gauge-slot globals), but calling
     * FUN_8c07cc50 on the selected slot(s) instead: `slot+0x40=3`, and
     * when mode==2 additionally `slot+0x3c=3`, `slot+0xc=0`,
     * `slot+0x10=0` -- the same fields API[440]'s FUN_8c07cb60 writes,
     * just state `3` (vs `2`) and scale `0` (vs `1.0`). Reads as the
     * "critical/collapsed" counterpart to API[440]'s "normal" gauge
     * state, on the same confirmed 3-slot HUD-gauge system (`hud_ah`/
     * `hud_ammo`/`hud_weapon`). Not confirmed by string evidence; would
     * need `FUN_8c07d808`'s read side traced further to pin down exactly
     * which visual state each value produces. 15 real corpus call sites
     * across 10 scripts, e.g. S27_HQ_1_AS.ASB. Ground-truthed via
     * FUN_8c02857c/FUN_8c07cba8/FUN_8c07cc50; see API[440] above for the
     * shared dispatch shape. No such system exists on this port, so pop
     * the 3 values to keep the stack balanced (previous stub popped
     * nothing — same bug class as API[397] etc.). */
    asb_pop_int(s);
    asb_pop_int(s);
    asb_pop_int(s);
}

static void api_442(asb_script_t *s)   /* [442] FUN_8c0285b8  drive_hud_gauge_slot(value, ?, slot) (tentative) */
{
    /* DC: pops 2 floats + 1 int, forwards to FUN_8c07e598 — **the exact
     * per-frame gauge-driver function** this project's boss-encounter
     * writeup already confirms the "Ramirez's Spiders" director calls
     * every frame to drive the boss-health gauge slot. This is the
     * direct script-facing entry point into that same confirmed HUD-
     * gauge system (`API[439]`/`[440]`/`[441]`/`[443]`) — but used here
     * OUTSIDE the boss encounter: sole real corpus caller is
     * `DSO_BANKSAFETYDOOR.ASB`, suggesting the same generic gauge slot
     * mechanism doubles as a **safe-cracking/lock progress bar** for
     * that prop script, not just boss health. Ground-truthed via
     * FUN_8c0285b8/FUN_8c07e598. No such HUD-gauge system exists on
     * this port, so pop the correct shape (previous stub already did
     * this correctly — label-only fix). */
    asb_pop_float(s);
    asb_pop_float(s);
    asb_pop_int(s);
}

static void api_443(asb_script_t *s)   /* [443] FUN_8c028600  set_hp_gauge_label -- the PLAYER's name, not a boss name */
{
    /* DC: pops 1 ref (a string) and forwards to FUN_8c07d1e8, which
     * `strcpy`s it into a fixed global text buffer, `0x8c2437fc`.
     * **Confirmed real consumer**: `FUN_8c07d808` -- the exact
     * `hud_ah` HP-gauge draw function this project's health/damage
     * investigation already ground-truthed as the real player HP bar
     * (`project_health_item_investigation`) -- draws this buffer's
     * contents directly via the confirmed `Font_EstileSmall` text
     * primitive as part of its own draw call. This is the real
     * script-facing "set the HP gauge's text label" call -- plausibly
     * used for the boss-fight HUD variant (mode `2`, already confirmed
     * to swap `hud_ah` for a distinct gauge slot) to show a boss name
     * alongside its health bar (e.g. "Ramirez," "Adam," etc.), though
     * not confirmed by any specific string this pass. 44 real corpus
     * call sites across 44 different scripts (1:1). Ground-truthed via
     * FUN_8c028600/FUN_8c07d1e8/FUN_8c07d808. This port's HUD has no
     * per-gauge text-label concept, so pop the ref to keep the stack
     * balanced (previous stub already did this correctly -- label-
     * only fix). */
    
    /* **Corrected 2026-07-31 (todo.md entry 23)**: the guess above that
     * this shows a *boss* name ("Ramirez", "Adam") is wrong. Resolving
     * the argument at every call site (`tools/api_string_args.py`):
     * **all 44 of 44 string arguments are 'Jack Wade'** -- the player's
     * own name, set once per level (44 sites / 44 scripts, 1:1). So the
     * HP gauge is labelled with the player character, not an opponent.
     * Nothing else about the writeup changes. */
    /* IMPLEMENTED 2026-08-19 (todo.md (261)).  `src/player_hp.c` now holds
     * the player's health, so the gauge this labels has something to
     * label.  The corpus check quoted above still stands: all 44 sites
     * pass "Jack Wade". */
    const char *label = asb_pop_str(s);
    player_hp_set_label(label);
}

static void api_444(asb_script_t *s)   /* [444] FUN_8c02861e  init_quickselect_menu -- was mislabeled "dialog_op" */
{
    /* Real body (FUN_8c0ae1c0) loads 7 "Interface_quickmenu"-prefixed UI
     * widget resources (named via a string-pointer table starting at
     * "quickselect_arrow_down") and creates a UI-element handle for each
     * via FUN_8c09934a -- the same widget-creation call already seen
     * setting up the Ship/Safe/Camera puzzle-launcher UIs earlier this
     * session. This is a weapon/gadget quick-select menu initializer,
     * not dialog logic. FUN_8c0ae1c0 takes no parameters and pops
     * nothing -- the previous stub's 5-value pop sequence (2 ints, 2
     * floats, a ref) had no basis in the decompile at all, the same
     * class of stack-imbalance bug already found and fixed for
     * API[397]/[399]/[415]; corrected to a true no-op. Needs the same
     * missing UI/menu framework as the puzzle-minigame family to
     * actually implement. */
    (void)s;
}

static void api_445(asb_script_t *s)   /* [445] FUN_8c028640  create_popup */
{
    /* DC: takes no VM operand — forwards the calling script's own
     * pointer into FUN_8c1127dc, which allocates a 128-byte struct
     * (type tag 4, a ~1-second duration field) and saves/switches to
     * modal mode 0x13 — a third distinct "modal overlay" mode alongside
     * mode 0xc (batch 21 puzzle minigames) and mode 0x12 (batch 22
     * dialog), all sharing the same save-mode/switch-mode/run
     * architecture. Reads as allocating a toast/achievement-style
     * popup notification (API[447] below activates/displays it).
     * Ground-truthed via FUN_8c028640 (todo.md's "Block 2 deep pass,
     * batch 23" find). Correct empty shape already. */
    (void)s;
}

static void api_446(asb_script_t *s)   /* [446] FUN_8c028654  subtitle_op */
{
    /* DC: takes no VM operand — forwards the calling script's own pointer
     * into FUN_8c112d44(_DAT_8c2e31c8), neither of which touches the VM
     * stack. Ground-truthed via FUN_8c028654. Fixed a real stack-imbalance
     * bug: the previous stub popped 1 float that the real function never
     * consumes — an over-pop that would have desynced the script's stack
     * (dangerous, same failure mode as the API[328]/[559] finding in
     * todo.md, not merely cosmetic like the "pop nothing" class of bug). */
    (void)s;
}

static void api_447(asb_script_t *s)   /* [447] FUN_8c028670  show_popup */
{
    /* DC: takes no VM operand — forwards the calling script's own
     * pointer into FUN_8c1128b8, the activate/display counterpart to
     * API[445]'s popup allocation above. Ground-truthed via
     * FUN_8c028670. Correct empty shape already. */
    (void)s;
}

static void api_448(asb_script_t *s)   /* [448] FUN_8c028684  menu_show */
{
    asb_pop_int(s);
}

static void api_449(asb_script_t *s)   /* [449] FUN_8c0286ac  config_seq_step_values(idx, a, b) (tentative, corrected) */
{
    /* DC: pops 3 ints (the last a 1-based step index, adjusted via
     * idx-1), forwards them to FUN_8c030898. CORRECTION: the whole
     * `API[449]`-`[456]` family sharing struct `DAT_8c148840` was
     * previously framed as a generic "menu-item-operation" cluster
     * (`menu_op1`-`op4`) — round-4 tracing of the family's remaining
     * untraced members (`API[452]`/`[454]`, previously empty stubs with
     * no body comment at all) reveals its real identity: a **step-
     * sequence/code-entry puzzle widget**, not a menu. The struct
     * (allocated by an unlabeled constructor tied to a literal
     * `"Counter30"` HUD-font lookup) holds a fixed-length array of
     * "expected" values per step (`+0x18`, `u16[]`) plus a current-
     * step-position byte (`+3`) and a "submitted guess" int (`+8`).
     * `API[452]`'s target (`FUN_8c030994`) **advances to the next
     * step**: increments the position byte, accumulates a running
     * score from a value array, redraws a HUD digit, and on completing
     * all steps fires script event `6` with sub-code `2`. `API[453]`'s
     * target (`FUN_8c030a4e`) **submits the player's guess** (writes
     * `idx-1` into `+8`). `API[454]`'s target (`FUN_8c030a64`) **
     * validates the guess against the current step position**: guess-
     * too-low fires event `6`/sub-code `4`, guess-too-high fires event
     * `6`/sub-code `5`, an exact match clears the confirmed player-
     * visibility flag (`_DAT_8c2e1a38+3=0`), switches the confirmed
     * global game mode (`API[224]`'s own `FUN_8c073870`) to mode
     * `0x13`, and marks the puzzle solved. All 20 real corpus call
     * sites for this whole family are concentrated in
     * `S52_BOMB_SEWER_1`/`S52_BOMB_SEWER_2` (this API specifically:
     * `S22_GS.ASB`/`S27_HQ_1.ASB` — see the sibling comments below for
     * the family's actual concentration) — the level-name pairing with
     * "BOMB" plus a step-validated code-entry mechanic strongly
     * suggests a **bomb-defusal keypad/wire-sequence minigame**. This
     * specific API (`API[449]`) configures 2 per-step `u16` fields at
     * `+0x10`/`+0x14` — exact roles (e.g. correct-value vs. display
     * color) not individually disambiguated. Ground-truthed via
     * FUN_8c0286ac/FUN_8c030898/FUN_8c030994/FUN_8c030a4e/FUN_8c030a64.
     * No such puzzle exists on this port, so pop the 3 values to keep
     * the stack balanced (previous stub already did this correctly —
     * label-only fix). */
    asb_pop_int(s);
    asb_pop_int(s);
    asb_pop_int(s);
}

static void api_450(asb_script_t *s)   /* [450] FUN_8c0286e8  config_seq_step_timing (tentative, corrected) */
{
    /* DC: pops int, float, int, int (4 total, in that call order),
     * forwards a computed value (a squared duration, difficulty-scaled)
     * to FUN_8c0308c4 — same sequence/code-entry puzzle family as
     * `API[449]` above (see its comment for the full corrected system
     * identity), on the same `DAT_8c148840` struct. Writes 3 more per-
     * step fields, indexed by the same step index — a `u16` at `+0x18`,
     * a `u32` at `+0x1c` (the computed squared-duration value), and a
     * `u8` at `+0xc` — reads as a per-step timing/animation setup (a
     * squared duration matches an ease-in/ease-out curve shape, similar
     * to other interpolation math this project has found elsewhere).
     * Ground-truthed via FUN_8c0286e8/FUN_8c0308c4. No such puzzle
     * exists on this port, so pop the correct shape (previous stub
     * already did this correctly — label-only fix). */
    asb_pop_int(s);
    asb_pop_float(s);
    asb_pop_int(s);
    asb_pop_int(s);
}

static void api_451(asb_script_t *s)   /* [451] FUN_8c028760  reset_seq_puzzle (tentative, corrected) */
{
    /* DC: takes no VM operand — forwards the calling script's own
     * pointer straight into FUN_8c030914 — same sequence/code-entry
     * puzzle family as `API[449]` above (see its comment for the full
     * corrected system identity). Plausibly the puzzle's init/reset
     * entry point given the empty-operand shape matches a "start over"
     * call. Ground-truthed via FUN_8c028760. Correct empty shape
     * already. */
    (void)s;
}

static void api_452(asb_script_t *s)   /* [452] FUN_8c028774  advance_seq_step (tentative, corrected) */
{
    /* DC: takes no VM operand — forwards straight into FUN_8c030994,
     * now fully traced: the "advance to next step" half of the
     * `API[449]`-family sequence/code-entry puzzle (see `API[449]`'s
     * comment for the full corrected system identity). Increments the
     * current-step-position byte (`DAT_8c148840+3`); if still under the
     * configured step count (`+2`), accumulates a running score from a
     * per-step value array (`+0x1c`) and redraws a HUD digit via
     * `FUN_8c0b12e8`; if the sequence is already complete, resets state
     * instead (`FUN_8c0308fc`, which the previous empty-body stub gave
     * no hint of) and fires script event `6`/sub-code `2` via
     * `FUN_8c0dc278`. Was previously an entirely uncommented stub
     * despite already having the (accidentally) correct empty shape.
     * Ground-truthed via FUN_8c028774/FUN_8c030994. */
    (void)s;
}

static void api_453(asb_script_t *s)   /* [453] FUN_8c028790  submit_seq_guess(step_index) (tentative, corrected) */
{
    /* DC: pops 1 int (a 1-based step index, adjusted via idx-1),
     * forwards it to FUN_8c030a4e — the "submit a guess" half of the
     * `API[449]`-family sequence/code-entry puzzle (see `API[449]`'s
     * comment for the full corrected system identity): writes the
     * adjusted index straight into `DAT_8c148840+8`, the "submitted
     * guess" field `API[454]`'s validator reads back. Ground-truthed
     * via FUN_8c028790/FUN_8c030a4e. Pop the value (previous stub
     * already did this correctly — label-only fix). */
    asb_pop_int(s);
}

static void api_454(asb_script_t *s)   /* [454] FUN_8c0287b0  validate_seq_guess (tentative, corrected) */
{
    /* DC: takes no VM operand — forwards straight into FUN_8c030a64,
     * now fully traced: the **puzzle-solving validator** for the
     * `API[449]`-family sequence/code-entry puzzle (see `API[449]`'s
     * comment for the full corrected system identity and the exact
     * 3-way branch: guess-too-low fires event `6`/`4`, guess-too-high
     * fires event `6`/`5`, an exact match clears the player-visibility
     * flag, switches game mode to `0x13`, and marks the puzzle solved).
     * This is the single most important function in the whole family —
     * the actual win/lose-round check. Was previously an entirely
     * uncommented stub despite already having the (accidentally)
     * correct empty shape. Ground-truthed via FUN_8c0287b0/
     * FUN_8c030a64. */
    (void)s;
}

static void api_455(asb_script_t *s)   /* [455] FUN_8c0287d0  get_seq_step_number (tentative, corrected) */
{
    /* DC: takes no VM operand — forwards the calling script's own
     * pointer into FUN_8c030a40 (same sequence/code-entry puzzle family
     * as `API[449]`-`[454]` above, see `API[449]`'s comment for the
     * full corrected system identity), pushes `current_step_byte + 1`
     * — a 1-based step number, plausibly for HUD display ("step N of
     * M"). Ground-truthed via FUN_8c0287d0/FUN_8c030a40. No such puzzle
     * exists on this port, so push a 0 sentinel (previous stub already
     * did this correctly — label-only fix). */
    asb_push_int(s, 0);
}

static void api_456(asb_script_t *s)   /* [456] FUN_8c0287ee  get_seq_step_expected_value (tentative, corrected) */
{
    /* DC: takes no VM operand — calls FUN_8c030b4c() and pushes its
     * return value via FUN_8c0dc18a. CORRECTION: previously labeled
     * generic `menu_get_result`; now that the whole `API[449]`-family
     * struct is confirmed to be a sequence/code-entry puzzle (see
     * `API[449]`'s comment), this is specifically the "what value is
     * expected at the current step" getter — returns `-1` while the
     * puzzle is inactive (`DAT_8c148840+1 == 0`), otherwise looks up
     * the per-step expected-value array (`+0x18`) at the current step
     * index (`+3`). Ground-truthed via FUN_8c0287ee. A prior pass
     * already fixed a real bug here (had pop/push backwards); that fix
     * stands. That global isn't modeled on this port, so push a -1 "no
     * result" sentinel (matches FUN_8c030b4c's own -1 "not ready"
     * return) instead of the real value. */
    asb_push_int(s, -1);
}

static void api_457(asb_script_t *s)   /* [457] set_menu_item_highlight(state) — FUN_8c028818 -> FUN_8c030b78 */
{
    /* DC: pops 1 int (state), forwards it to FUN_8c030b78, part of the
     * same "menu-item-operation family" as API[449]-[456] (API[456] =
     * confirmed `menu_get_result`, reading the same `DAT_8c148840`
     * struct). FUN_8c030b78 resolves two object refs (prev-selected and
     * current-selected menu item, via the confirmed `get_object_ref`/
     * `FUN_8c0567f8`, indexed off `DAT_8c148840+0x10`/`+0x14`) and sets
     * their visibility/highlight-toggle byte (offset +3, the same field
     * used everywhere else this session for hilight/select sprite
     * variants — see `init_punch_interface`'s `_select`/`_start_hilight`
     * pattern): if `DAT_8c148840+1 == 0` both are forced off (deselect,
     * e.g. leaving the menu), otherwise one gets `state` and the other
     * gets `1-state` — i.e. mutually-exclusive highlight between the
     * previous and current cursor position. No return value.
     * Ground-truthed via FUN_8c028818 -> FUN_8c030b78. Pop the value
     * (previous stub popped nothing — same bug class as API[397] etc.). */
    asb_pop_int(s);
}

static void api_458(asb_script_t *s)   /* [458] FUN_8c028834  menu_close */
{
    /* DC: takes no VM operand — forwards the calling script's own pointer
     * into FUN_8c030c0e, which touches a VMU-related global (DAT_8c148840)
     * directly and never calls a push-helper. Ground-truthed via
     * FUN_8c028834. Fixed a real stack-imbalance bug: the previous stub
     * pushed an ungrounded 0 sentinel that the real function never
     * pushes — an over-push that would desync the next opcode's stack
     * read (same dangerous class as the API[560]/[446] over-pop fixes
     * above, mirrored onto pushes). */
    (void)s;
}

static void api_459(asb_script_t *s)   /* [459] tick_menu_cursor_input — FUN_8c028854 -> FUN_8c030ca0 */
{
    /* DC: takes no VM operand — forwards the calling script's own pointer
     * into FUN_8c030ca0, same "menu-item-operation family" as API[457]/
     * set_menu_item_highlight and API[456]/menu_get_result (all sharing
     * the `DAT_8c148840` menu-state struct). Guarded on a confirmed
     * button-state check (`FUN_8c07100c(0xbc, 0)`, the bitfield getter
     * already ground-truthed elsewhere this session), it then reads 3
     * more input values (`FUN_8c07107e(4)`/`(5)`/`(6)`, an untraced
     * analog-axis/D-pad reader) into `DAT_8c148840+4` as a combined
     * 16-bit cursor-delta value, writes `DAT_8c148840[3]` (a byte from a
     * 4th input read) and sets the struct's leading state byte to `3`
     * plus a flag byte to `1`, then draws a white-tinted UI element
     * (`FUN_8c0b12e8`, fixed colour `0xffffff00`). Reads as the **per-
     * frame input-polling tick for the menu cursor** (reads controller
     * axes/buttons, updates the cursor-delta and a "just moved" state).
     * No menu system exists on this port, so this stays a no-op.
     * Ground-truthed via FUN_8c028854 -> FUN_8c030ca0. Correct empty
     * shape already. */
    (void)s;
}

static void api_460(asb_script_t *s)   /* [460] FUN_8c028868  screen_effect */
{
    /* DC: takes no VM operand — forwards the calling script's own pointer
     * into FUN_8c0320d8, which is a genuinely empty `{ return; }` (dead
     * on this build, or its body was optimized away). Ground-truthed via
     * FUN_8c028868. Fixed a real stack-imbalance bug: the previous
     * stub's ungrounded 0 push had no basis in the decompile — same
     * over-push bug class as API[458] above. */
    (void)s;
}

/* ------------------------------------------------------------------ */
/* ActionPoint pool (API[461]-[466]) -- the direct script-facing side  */
/* of the same "ActionPoint" system found via API[464]'s zone tree     */
/* (see asb_actionpoint_zone_classify above). Ground-truthed by        */
/* reading each of FUN_8c0183ec (init)/FUN_8c018480 (register)/        */
/* FUN_8c018564 (mark valid)/FUN_8c018864 (disable)/FUN_8c018888 (set  */
/* field) in full: a capacity-bounded array of 0x30-byte records        */
/* (base _DAT_8c189a74, capacity _DAT_8c189a70, count _DAT_8c189a6c),   */
/* each holding an owner handle (+0x18, -1 = none), a type id (+0x1c),  */
/* an "active this frame" flag (+0x24, set by mark-valid, the same      */
/* primitive the zone-driven bulk activation in FUN_8c018c60 calls),    */
/* a "disabled" flag (+0x28, gates both mark-valid and the field        */
/* setter), and a generic script-settable value (+0x2c). Offsets        */
/* 0x00-0x17 (24 bytes = 6 floats) are never explicitly stored by       */
/* FUN_8c018480 in the decompile -- the copy happens via two opaque     */
/* FUN_8c123e20() calls the decompiler couldn't resolve arguments for,  */
/* an FPU-register-passing artifact already seen elsewhere in this      */
/* codebase -- so the exact position/direction field split below is a  */
/* best-effort label, NOT ground-truthed. This doesn't affect          */
/* correctness: nothing on this port reads these fields back (no        */
/* waypoint/cover-point/AI-navigation consumer exists here), so only    */
/* the VM pop count/order and the register call's pushed return value  */
/* are load-bearing -- both of those are confirmed byte-for-byte from   */
/* the decompile. */
typedef struct {
    float pos[3];   /* first 3 of 6 popped floats at registration -- exact field split unconfirmed, see above */
    float dir[3];   /* remaining 3 popped floats */
    int   type_id;  /* DC +0x1c */
    int   owner;    /* DC +0x18, -1 = none */
    int   active;   /* DC +0x24 */
    int   disabled; /* DC +0x28 */
    int   field_2c; /* DC +0x2c, generic script-settable value (api_466) */
} AsbActionPoint;

#define ASB_ACTIONPOINT_SANITY_CAP 4096
static AsbActionPoint *g_actionpoints = NULL;
static int g_actionpoint_capacity = 0;
static int g_actionpoint_count = 0;

/* Zone -> ActionPoint-index-list table (DAT_8c147b58/DAT_8c147b5c on the
 * DC), loaded from the .apt file's second section by API[468] (see
 * below). Per-frame, FUN_8c018c60 indexes this table with a zone id and
 * bulk-marks every listed ActionPoint "active" -- but that zone id is
 * `_DAT_8c2e1e34`, which FUN_8c04ec14 sets from the *room-trigger* grid's
 * classification (Follow-up 5's asb_trigger_grid_classify machinery), NOT
 * from this API[464]/asb_actionpoint_zone_classify tree's own result --
 * an unexpected cross-wire between the two systems that isn't confirmed
 * precisely enough to wire up yet (which specific grid/room feeds that
 * global needs more tracing). Stored here as a hook for a future pass;
 * not consumed anywhere yet, same as asb_ambience_zone_classify was
 * between Follow-up 2 and Follow-up 7. */
static AptZoneList *g_actionpoint_zone_lists = NULL;
static int g_actionpoint_zone_list_count = 0;

static void api_461(asb_script_t *s)   /* [461] FUN_8c028884  init_actionpoint_pool(capacity) */
{
    int capacity = asb_pop_int(s);
    free(g_actionpoints);
    g_actionpoints = NULL;
    if (capacity < 0) capacity = 0;
    if (capacity > ASB_ACTIONPOINT_SANITY_CAP) capacity = ASB_ACTIONPOINT_SANITY_CAP;
    if (capacity > 0) g_actionpoints = calloc((size_t)capacity, sizeof(AsbActionPoint));
    g_actionpoint_capacity = g_actionpoints ? capacity : 0;
    g_actionpoint_count = 0;
}

static void api_462(asb_script_t *s)   /* [462] FUN_8c0288a8  register_actionpoint(f0..f5, type_id) -> index */
{
    /* Pop order matches FUN_8c0288a8 exactly: 6 floats then 1 int, in
     * that call order. See the pool comment above for why the exact
     * float-to-field mapping is a best-effort label, not ground truth. */
    float raw[6];
    for (int i = 5; i >= 0; i--) raw[i] = asb_pop_float(s);
    int type_id = asb_pop_int(s);

    int index = -1;
    if (g_actionpoints && g_actionpoint_count < g_actionpoint_capacity) {
        index = g_actionpoint_count++;
        AsbActionPoint *ap = &g_actionpoints[index];
        ap->pos[0] = raw[0]; ap->pos[1] = raw[1]; ap->pos[2] = raw[2];
        ap->dir[0] = raw[3]; ap->dir[1] = raw[4]; ap->dir[2] = raw[5];
        ap->type_id = type_id;
        ap->owner = -1;
        ap->active = 0;
        ap->disabled = 0;
        ap->field_2c = 0;
    } else {
        fprintf(stderr, "[asb] register_actionpoint: pool full or uninitialized (cap=%d)\n",
                g_actionpoint_capacity);
    }
    asb_push_int(s, index);
}

static void api_463(asb_script_t *s)   /* [463] FUN_8c028924  mark_actionpoint_valid(index) */
{
    int index = asb_pop_int(s);
    if (!g_actionpoints || index < 0 || index >= g_actionpoint_count) {
        fprintf(stderr, "[asb] mark_actionpoint_valid: invalid index %d\n", index);
        return;
    }
    AsbActionPoint *ap = &g_actionpoints[index];
    if (!ap->disabled) ap->active = 1;
}

static void api_464(asb_script_t *s)   /* [464] FUN_8c02894c  load_actionpoint_zone_resource(arg1, arg2) */
{
    /* Exact structural sibling of api_226 -- see the
     * asb_actionpoint_zone_classify comment above for the full trace. */
    const char *arg2 = asb_pop_str(s);
    const char *arg1 = asb_pop_str(s);

    if (g_actionpoint_zone_loaded) {
        act_free(&g_actionpoint_zone_tree);
        g_actionpoint_zone_loaded = 0;
    }

    if (act_resolve_and_load(arg1, arg2, "TRIGGERS", &g_actionpoint_zone_tree)) {
        g_actionpoint_zone_loaded = 1;
        fprintf(stderr, "[asb] load_actionpoint_zone_resource: loaded '%s%s' (%d nodes, %d polys, %d points)\n",
                arg1 ? arg1 : "", arg2 ? arg2 : "",
                g_actionpoint_zone_tree.node_count, g_actionpoint_zone_tree.poly_count,
                g_actionpoint_zone_tree.point_count);
    } else {
        fprintf(stderr, "[asb] load_actionpoint_zone_resource: '%s%s' not found under assets/<level>/\n",
                arg1 ? arg1 : "", arg2 ? arg2 : "");
    }
}

static void api_465(asb_script_t *s)   /* [465] FUN_8c0289c0  disable_actionpoint(index) */
{
    int index = asb_pop_int(s);
    if (!g_actionpoints || index < 0 || index >= g_actionpoint_count) {
        fprintf(stderr, "[asb] disable_actionpoint: invalid index %d\n", index);
        return;
    }
    g_actionpoints[index].disabled = 1;
}

static void api_466(asb_script_t *s)   /* [466] FUN_8c0289e8  set_actionpoint_field(index, value) */
{
    /* LIFO pop: FUN_8c0289e8 pops uVar1 then uVar2 and calls
     * FUN_8c018888(uVar2, uVar1); FUN_8c018888(param_1, param_2) stores
     * param_2 at +0x2c indexed by param_1 -- so uVar2 (popped 2nd, the
     * script's 1st operand) is the index and uVar1 (popped 1st) is the
     * value. */
    int value = asb_pop_int(s);
    int index = asb_pop_int(s);
    if (!g_actionpoints || index < 0 || index >= g_actionpoint_count) {
        fprintf(stderr, "[asb] set_actionpoint_field: invalid index %d\n", index);
        return;
    }
    if (!g_actionpoints[index].disabled) g_actionpoints[index].field_2c = value;
}

static void api_467(asb_script_t *s)   /* [467] FUN_8c028a18  set_prop_state_field_by_id(id, value) (tentative, low confidence) */
{
    /* DC: pops 2 ints, forwards to FUN_8c0188c0 — a linear scan over a
     * 0x30-byte-stride table (`_DAT_8c189a74`, count `_DAT_8c189a6c`)
     * for an entry whose `+0x2c` id field matches the first popped
     * value, writing the 2nd popped value into that entry's `+0x28`
     * field. The table itself isn't otherwise identified (no
     * constructor/consumer traced this pass). 6 real corpus call sites
     * across 3 scripts, all DSO_FUELPUMP/DSO_GAS_BIKE-family explosive/
     * interactive-prop scripts — plausibly a generic per-prop-instance
     * state table indexed by a script-assigned id, but not confirmed.
     * Ground-truthed via FUN_8c028a18/FUN_8c0188c0. No such table
     * exists on this port, so pop the 2 values (previous stub already
     * did this correctly — label-only fix). */
    asb_pop_int(s);
    asb_pop_int(s);
}

static void api_468(asb_script_t *s)   /* [468] FUN_8c028a48  load_actionpoint_resource(arg1, arg2) */
{
    /* LIFO pop, same convention as api_226/api_464. */
    const char *arg2 = asb_pop_str(s);
    const char *arg1 = asb_pop_str(s);

    AptFile apt;
    if (!apt_resolve_and_load(arg1, arg2, &apt)) {
        fprintf(stderr, "[asb] load_actionpoint_resource: '%s%s' not found under assets/<level>/ACTIONPOINTS/\n",
                arg1 ? arg1 : "", arg2 ? arg2 : "");
        return;
    }

    /* Mirrors FUN_8c018920: only (re)allocate the pool if it doesn't
     * already exist (a prior API[461] call could have set one up);
     * otherwise append onto whatever's already there. Either way the
     * live count is reset to reserved_count first, reserving index 0 (and
     * any further reserved slots) as a placeholder, matching every real
     * .apt sample (reserved_count == 1 in all 14 checked). */
    if (!g_actionpoints) {
        int capacity = apt.reserved_count + apt.entry_count + 1;
        if (capacity > ASB_ACTIONPOINT_SANITY_CAP) capacity = ASB_ACTIONPOINT_SANITY_CAP;
        if (capacity > 0) g_actionpoints = calloc((size_t)capacity, sizeof(AsbActionPoint));
        g_actionpoint_capacity = g_actionpoints ? capacity : 0;
    }
    g_actionpoint_count = apt.reserved_count;
    if (g_actionpoint_count > g_actionpoint_capacity) g_actionpoint_count = g_actionpoint_capacity;

    for (int i = 0; i < apt.entry_count && g_actionpoint_count < g_actionpoint_capacity; i++) {
        AptEntry *src = &apt.entries[i];
        AsbActionPoint *ap = &g_actionpoints[g_actionpoint_count++];
        ap->pos[0] = src->pos[0]; ap->pos[1] = src->pos[1]; ap->pos[2] = src->pos[2];
        ap->dir[0] = src->dir[0]; ap->dir[1] = src->dir[1]; ap->dir[2] = src->dir[2];
        ap->type_id = src->type_id;
        ap->owner = -1;
        ap->active = 0;
        ap->disabled = 0;
        ap->field_2c = 0;
    }

    /* Transfer ownership of the zone-index table to the persistent global
     * (see its declaration above); entries[] is no longer needed once
     * copied into g_actionpoints. */
    for (int i = 0; i < g_actionpoint_zone_list_count; i++) free(g_actionpoint_zone_lists[i].indices);
    free(g_actionpoint_zone_lists);
    g_actionpoint_zone_lists = apt.zones;
    g_actionpoint_zone_list_count = apt.zone_count;
    free(apt.entries);

    fprintf(stderr, "[asb] load_actionpoint_resource: loaded '%s%s' (%d entries, %d zone lists, pool count now %d/%d)\n",
            arg1 ? arg1 : "", arg2 ? arg2 : "", apt.entry_count, apt.zone_count,
            g_actionpoint_count, g_actionpoint_capacity);
}

static void api_469(asb_script_t *s)   /* [469] FUN_8c028358  launch_confirm_dialog() */
{
    /* FUN_8c028358 forwards straight to FUN_8c08055c(void) -- confirmed
     * genuinely parameterless (builds the "Interface_selection_" Yes/No
     * modal, already documented in todo.md's Block 2 batch 5 row) -- so
     * this stub correctly pops nothing already; needs the same missing
     * modal-dialog UI framework as the puzzle-minigame launchers. */
    (void)s;
}

static void api_470(asb_script_t *s)   /* [470] FUN_8c028370  init_confirm_dialog(str_a, str_b) -> result */
{
    /* FUN_8c028370 pops 2 refs (FUN_8c0dc162x2) and calls
     * FUN_8c0809ec(str_b, str_a) -- sets up the same confirm-dialog family
     * as api_469/472 (string args are message text, per its
     * FUN_8c07b640(0x8c24766c) sibling call also seen in api_472's real
     * function) and returns an init/status flag. Was a bare stub with no
     * pops at all -- a real stack-imbalance bug (same class as this
     * session's earlier API[397]/[399]/[415]/[444]/[490] fixes). Return
     * value semantics aren't confirmed; pushes a placeholder 0, same
     * convention as api_460's unimplemented screen_effect. */
    asb_pop_ref(s);
    asb_pop_ref(s);
    asb_push_int(s, 0);
}

static void api_471(asb_script_t *s)   /* [471] FUN_8c0283ac  launch_elevator_puzzle() */
{
    /* FUN_8c0283ac forwards to FUN_8c07f470(void) -- confirmed
     * parameterless, and its body is unambiguous: builds
     * "Interface_elevator_*" widgets (elevator_back/select/key_1..4),
     * the Elevator entry of the already-documented puzzle-minigame family
     * (todo.md Phase 7's "Puzzle minigames" row: ColorCode/Bankhack/Ship/
     * Camera/Safe/Elevator/TenDigit/Punch/Redwood) -- needs the same
     * missing modal-minigame UI framework, not implemented here. This
     * stub correctly pops nothing already. */
    (void)s;
}

static void api_472(asb_script_t *s)   /* [472] FUN_8c0283c4  init_confirm_dialog2(int_c, int_d, str_a, str_b) -> result */
{
    /* FUN_8c0283c4 pops 2 ints then 2 refs, in that order
     * (FUN_8c0dc150 x2, FUN_8c0dc162 x2), and calls
     * FUN_8c07f5bc(str_b, str_a, int_d, int_c) -- a second confirm-dialog
     * init variant (same DAT_8c243c-range globals as api_470's
     * FUN_8c0809ec, same FUN_8c073870(9)/scene-transition-mode pattern
     * already documented driving the RedFight QTE elsewhere in todo.md).
     * Was a bare stub with no pops -- another real stack-imbalance bug,
     * same class as api_470 above. Return semantics unconfirmed; pushes
     * a placeholder 0. */
    asb_pop_int(s);
    asb_pop_int(s);
    asb_pop_ref(s);
    asb_pop_ref(s);
    asb_push_int(s, 0);
}

static void api_473(asb_script_t *s)   /* [473] FUN_8c028418  init_enter_code_keypad_widgets (tentative) */
{
    /* DC: takes no VM operand — forwards the calling script's own
     * pointer into FUN_8c080d58, part of the ENTER_CODE ten-digit
     * keypad PIN-entry state machine. Ground-truthed via FUN_8c028418
     * (todo.md's "Block 2 deep pass, batch 5" find). No keypad UI
     * exists on this port, so correct empty shape already. */
    (void)s;
}

static void api_474(asb_script_t *s)   /* [474] FUN_8c028430  run_enter_code_keypad(a,b,c,d) (tentative) */
{
    /* DC: pops 4 ints, forwards them to FUN_8c080e58 — same ENTER_CODE
     * PIN-entry state machine as API[473] above (builds a code string
     * digit-by-digit). Pushes 1 int result. Ground-truthed via
     * FUN_8c028430. Pop the 4 values and push a 0 sentinel (previous
     * stub did neither — same bug class as API[397] etc.). */
    asb_pop_int(s);
    asb_pop_int(s);
    asb_pop_int(s);
    asb_pop_int(s);
    asb_push_int(s, 0);
}

static void api_475(asb_script_t *s)   /* [475] exit_pin_entry_mode — FUN_8c028480 -> FUN_8c081146 -> FUN_8c073870 */
{
    /* DC: takes no VM operand — forwards the calling script's own pointer
     * into FUN_8c081146, which calls FUN_8c073870(DAT_8c243ec0) — the
     * confirmed scene-transition-mode dispatcher (same function driving
     * mode 9 for API[477]/enter_special_interaction_mode and the RedFight
     * QTE) — restoring the scene-transition mode that was active *before*
     * entry, saved into that exact global by FUN_8c080e58 (the "ENTER_
     * CODE_" ten-digit-keypad PIN-entry state machine, todo.md's "Block 2
     * deep pass, batch 6" find — that function is the sole other writer
     * of `DAT_8c243ec0`, and isn't itself CALL_API-facing). Then sets the
     * confirmed player-handle flag `_DAT_8c2e1a38+3 = 1`, re-enabling the
     * player that entry presumably disabled. Net effect: **close the PIN-
     * entry keypad UI and return control to the player.** Ground-truthed
     * via FUN_8c028480 -> FUN_8c081146 -> FUN_8c073870, cross-referenced
     * against FUN_8c080e58's only other write of DAT_8c243ec0. Correct
     * empty shape already. */
    (void)s;
}

static void api_476(asb_script_t *s)   /* [476] FUN_8c028494  init_punch_interface -- was mislabeled "map_op" */
{
    /* NOT a map op -- ground-truthed via FUN_8c07fabc's actual body: it
     * creates a cluster of UI widgets (via the confirmed generic
     * widget-creation call FUN_8c09934a, same one used by API[14]/[444])
     * named "Interface_punch_back"/"_empty"/"_select"/"_start_hilight"
     * (with German/French/Spanish localized variants of the last one,
     * selected via the same g_config.language-equivalent global
     * API[332]/[562] read/write) -- a "punch" HUD/combo-meter widget set,
     * unrelated to any map. Takes no VM operand, forwards the calling
     * script's own pointer into FUN_8c07fabc, which never calls a
     * pop-helper. The previous stub's 1-int pop had no basis in the
     * decompile (same dangerous over-pop class as API[560]/[446]/[535]),
     * already fixed to the correct empty shape. No menu/HUD widget system
     * exists on this port, so this stays a no-op. */
    (void)s;
}

static void api_477(asb_script_t *s)   /* [477] enter_special_interaction_mode(target_ref, resource_ref) -> 1 — FUN_8c0284b0 -> FUN_8c07fe70 */
{
    /* DC: pops 2 refs (target_ref, resource_ref), forwards them to
     * FUN_8c07fe70, which: saves the *current* scene-transition state
     * (via the confirmed FUN_8c073980 getter, todo.md's "Deep re-pass
     * 14" `get_transition_state` find) into DAT_8c243d70 for later
     * restore, resolves resource_ref plus a second fixed resource via
     * FUN_8c07b640, disables the player (clears the confirmed player-
     * handle flag `_DAT_8c2e1a38+3`), and forces the scene-transition-
     * mode dispatcher FUN_8c073870 to the same **mode 9** already tied to
     * the RedFight QTE elsewhere — i.e. this is a **generic "enter a
     * special full-screen interaction" launcher** (QTE/keypad-style),
     * with API[478] below being its exact restore/exit counterpart
     * (reads back the same DAT_8c243d70 and re-enables the player). Sole
     * caller of FUN_8c07fe70 in the whole binary — confirmed 1:1 with
     * this API slot. Always returns 1. Ground-truthed via FUN_8c0284b0
     * -> FUN_8c07fe70 -> FUN_8c073980/FUN_8c073870. Pop the 2 refs and
     * push a 1 (matching the DC's unconditional `return 1`, previous
     * stub did neither — same bug class as API[397] etc.). */
    asb_pop_ref(s);
    asb_pop_ref(s);
    asb_push_int(s, 1);
}

static void api_478(asb_script_t *s)   /* [478] exit_special_interaction_mode — FUN_8c0284ec -> FUN_8c07ff24 -> FUN_8c073870 */
{
    /* DC: takes no VM operand — forwards the calling script's own pointer
     * into FUN_8c07ff24, which calls FUN_8c073870(DAT_8c243d70), restoring
     * the scene-transition mode saved by API[477]/enter_special_
     * interaction_mode (FUN_8c07fe70, the sole other writer of
     * DAT_8c243d70), then sets `_DAT_8c2e1a38+3 = 1` — the exact
     * restore/exit counterpart of API[477], same relationship as
     * API[475]/exit_pin_entry_mode has to FUN_8c080e58. Net effect:
     * **exit whatever mode-9 interaction API[477] launched and return
     * control to the player.** See API[477]'s comment for the full
     * FUN_8c073870/FUN_8c073980 ground-truth trail. Ground-truthed via
     * FUN_8c0284ec -> FUN_8c07ff24 -> FUN_8c073870, cross-referenced
     * against FUN_8c07fe70's only other write of DAT_8c243d70. Correct
     * empty shape already. */
    (void)s;
}

static void api_479(asb_script_t *s)   /* [479] FUN_8c028a78  break_path_edge(name, ax,ay,az, bx,by,bz) */
{
    /* CORRECTED 2026-08-07 — was "resolve_nearest_path_segment", read as
     * a caching helper. It is not a cache: it is one of a four-call
     * family that BREAKS and REPAIRS edges of the .AGD PATH navigation
     * graph at runtime. The developers' own name for the mechanism is on
     * screen in their debug menu: "RENDER BROKEN PATHS" (0x8c1367d0, in
     * ENEMY OPTIONS MENU).
     *
     *   [479] FUN_8c028a78 -> FUN_8c01f048 -> FUN_8c01ec40   break  edge
     *   [480] FUN_8c028afc -> FUN_8c01f3fe -> FUN_8c01f100   repair edge
     *   [481] FUN_8c028b80 -> FUN_8c01f4bc -> FUN_8c01eddc   break  node
     *   [482] FUN_8c028be0 -> FUN_8c01f530 -> FUN_8c01ef14   repair node
     *
     * DAT_8c24fa04 is the global PATH registry (docs/formats.md, "PATH —
     * patrol-path navigation graph"), NOT a generic named-record table.
     * This call resolves the path by name, finds the node nearest each of
     * the 2 points (XZ distance via FUN_8c01155a), and registers that
     * index pair as broken in a per-path 0x208-byte record (table
     * 0x8c189ed8, count DAT_8c147c44, 128 pair slots). FUN_8c01ec40
     * dedups in BOTH orderings — the edge is undirected.
     *
     * The break really is honoured by the AI: FUN_8c0658e0 expands the
     * current node's neighbours and calls FUN_8c01f2ba(enemy+0x24 path,
     * enemy+0x2c current node, link), skipping every link it reports as
     * broken; FUN_8c01e5d2, the reachability query behind the search-point
     * allocator, reads the same table.
     *
     * No navigation graph exists on this port, so pop the correct shape
     * (unchanged — the fix is the label and the reasoning). */
    asb_pop_float(s);
    asb_pop_float(s);
    asb_pop_float(s);
    asb_pop_float(s);
    asb_pop_float(s);
    asb_pop_float(s);
    asb_pop_ref(s);
}

static void api_480(asb_script_t *s)   /* [480] FUN_8c028afc  repair_path_edge — see WARNING */
{
    /* WARNING, 2026-08-07: the body below is a PORT-LOCAL INVENTION, not
     * DC behaviour. The ROM's FUN_8c028afc pops the same 6 floats + name
     * ref, but resolves the name in the PATH registry DAT_8c24fa04 and
     * calls FUN_8c01f3fe -> FUN_8c01f100, i.e. it REPAIRS the previously
     * broken graph edge between the nodes nearest those 2 points — the
     * exact inverse of API[479]. There is no trigger zone, no AABB and no
     * label storage anywhere in it. See api_479's comment for the full
     * four-call family and the ROM evidence.
     *
     * The zone table this fills (g_asb_trigger_zones) is consumed by
     * game_main.c's per-frame loop, so it is deliberately left in place
     * rather than deleted — removing it would silently disable that
     * feature. It should either be renamed to something that does not
     * claim to be API[480], or moved out of the API table entirely.
     *
         *
     * NEW EVIDENCE 2026-08-12 (todo.md (183)), which strengthens the case for
     * removal but does not make the call: the zone table this fills is read by
     * game_main.c's per-frame AABB loop, which fires script event 9 -- one line
     * after asb_ambience_zone_dispatch_events already fired the same event from
     * the real, ROM-derived .ACT zone classification. So the port has two
     * producers for event 9, one attested and one invented, and the invented
     * one works on boxes spanned by two patrol-graph node positions (with the
     * loop expanding "degenerate" dimensions by +-200 to make them enterable).
     *
     * DECIDED 2026-08-12: asked, and the answer was "leave it". This is a
     * carried state, not an open task -- do not reopen it on the strength of
     * either argument below; both are known and were weighed.
     *
     * I removed this body once and put it back: the earlier pass had already
     * decided to keep it, on the recorded grounds that deleting it would
     * silently drop a visible feature and that its consumer lives in a file
     * with the user's uncommitted work. That reasoning still holds; only the
     * user can shrink the port's feature set. Also now traced: API[479]/[480]
     * are the per-POINT block/unblock pair (FUN_8c01ec40 / FUN_8c01f100) next
     * to the already-documented per-NODE pair API[481]/[482]
     * (FUN_8c01eddc / FUN_8c01ef14).
     *
     * Stack (push order): ref label, min_x, min_y, min_z, max_x, max_y, max_z
     * Pop LIFO: max_z first, label last. */
    float max_z = asb_pop_float(s);
    float max_y = asb_pop_float(s);
    float max_x = asb_pop_float(s);
    float min_z = asb_pop_float(s);
    float min_y = asb_pop_float(s);
    float min_x = asb_pop_float(s);
    const char *label = asb_pop_str(s);
    if (g_asb_trigger_zone_count < ASB_MAX_TRIGGER_ZONES) {
        AsbTriggerZone *z = &g_asb_trigger_zones[g_asb_trigger_zone_count++];
        z->label = label;
        z->min_x = min_x; z->min_y = min_y; z->min_z = min_z;
        z->max_x = max_x; z->max_y = max_y; z->max_z = max_z;
        fprintf(stderr, "[asb] zone[%d] '%s'  x=[%.0f,%.0f] z=[%.0f,%.0f]\n",
                g_asb_trigger_zone_count - 1,
                (label && *label) ? label : "(null)",
                min_x, max_x, min_z, max_z);
    }
}

static void api_481(asb_script_t *s)   /* [481] FUN_8c028b80  break_path_node */
{
    /* CORRECTED 2026-08-07 — was "spawn_named_decal". There is no decal
     * here at all. DAT_8c24fa04 is the global .AGD PATH registry (see
     * docs/formats.md, "PATH — patrol-path navigation graph"), so
     * FUN_8c0a1c68(&DAT_8c24fa04, ref) resolves a PATH BY NAME, and
     * FUN_8c01f4bc(path, pos) finds the path node nearest pos, then
     * FUN_8c01eddc(path, node) appends every one of that node's edges
     * (node, neighbour) to a per-path 0x208-byte blocked-edge record
     * (table 0x8c189ed8, count DAT_8c147c44, 128 pair slots).
     * FUN_8c01e5d2 — the graph distance/reachability query the enemy AI
     * uses — reads that same table (loads at 0x8c01e71a/0x8c01e734), so
     * this really does close off part of the navigation graph.
     * The corpus settles it: the ONLY caller is DSO_LAB_CONSOLE.ASB (the
     * Adam boss console) and the only string in that file is
     * "Adam2Path" — a path name, in an arena that opens up in stages.
     * Not modeled on this port; pop the 4 values to stay balanced. */
    asb_pop_float(s); asb_pop_float(s); asb_pop_float(s);
    asb_pop_ref(s);
}

static void api_482(asb_script_t *s)   /* [482] FUN_8c028be0  repair_path_node */
{
    /* CORRECTED 2026-08-07 — was "spawn_named_decal2". Same shape as
     * API[481], but forwards to FUN_8c01f530 → FUN_8c01ef14, which
     * REMOVES every blocked-edge pair mentioning that node (matching in
     * either slot). It is the exact inverse of API[481], not a second
     * decal variant. Not modeled on this port. */
    asb_pop_float(s); asb_pop_float(s); asb_pop_float(s);
    asb_pop_ref(s);
}

static void api_483(asb_script_t *s)   /* [483] load_shadow_volumes — FUN_8c028c40 */
{
    /* DC: pops 1 ref (a level name), forwards to FUN_8c0cf654, which opens
     * the newly-identified format "ShadowVolumes\<name>.avt" (real .avt
     * extension confirmed; only 5 real files exist, one per level with
     * cast shadows -- see docs/formats.md's new "AVT" section for the full
     * spec). Reads a real 2-level structure: a top-level flat array of
     * u16-count x 20-byte plane-shaped records, then a 2nd array of 8-byte
     * group headers (u16 sub-count + 2 sign-negated-in-place signed bytes,
     * plausibly a packed light-relative extrusion direction) each owning
     * its own sub-count x 20-byte record array (same 20-byte shape as the
     * top-level one). Distinct from the already-documented cheap
     * ground-shadow-decal system (API[152]/[153], a KAMUI-SDK hardware
     * decal) -- this is a separate, file-backed stencil/silhouette
     * shadow-volume geometry loader. 13 real corpus call sites, e.g.
     * S14_FA.ASB, where the call sits directly among other already-
     * documented room-init calls (API[220]/[221] collision trees, API[226]
     * .ACT, API[225] AGD gamedata) -- strong structural evidence this is
     * itself a room-load-time resource loader. No return value consumed
     * at any real call site. Ground-truthed via FUN_8c028c40/FUN_8c0cf654.
     * No shadow-volume system exists on this port, so pop the ref to keep
     * the stack balanced (previous stub already did this correctly --
     * label-only fix, now no longer tentative). */
    asb_pop_ref(s);
}

static void api_484(asb_script_t *s)   /* [484] FUN_8c028da8  noop_484 (confirmed) */
{
    /* DC: confirmed genuine no-op (empty function body, no params).
     * Ground-truthed via FUN_8c028da8 — correct shape already. */
    (void)s;
}

static void api_485(asb_script_t *s)   /* [485] FUN_8c028db2  set_position3d */
{
    /* DC: pops 3 floats (x,y,z — FUN_8c0dc178 x3), forwards them to an
     * untraced FUN_8c09b7a4 (a genuine void(void) that just zeroes a
     * global, DAT_8c15143c — not a real position setter despite this
     * API's inherited label; label likely stale, not re-verified here).
     * No push at all. Ground-truthed via FUN_8c028db2. Fixed a real
     * stack-imbalance bug: the previous stub popped nothing and pushed
     * an ungrounded 0 — backwards on both counts (same class as the
     * over/under pop-push fixes above). */
    asb_pop_float(s); asb_pop_float(s); asb_pop_float(s);
}

static void api_486(asb_script_t *s)   /* [486] FUN_8c028c64  init_race_checkpoint_state */
{
    /* DC: pops 1 int (race_id, matching the same id API[491]/Race_Setup
     * just indexed via &DAT_8c25b0c4), forwards it to FUN_8c0b0730(0,
     * race_id), pushes 1 int result. Ground-truthed further (2026-07-17,
     * todo.md's "Checkpoint / autosave" resolution): FUN_8c0b0730
     * allocates the runtime 8-slot (0x8c bytes each) checkpoint-tracking
     * record for the bike-race minigame used by the "License" driving
     * tests (LICENCE_A01/AA01/B01/C01.ASB, corpus-confirmed 4/4 real call
     * sites, always paired with API[490]/API[492] right after). Pop the
     * value and push a 0 sentinel (previous stub did neither — same bug
     * class as API[397] etc.). */
    asb_pop_int(s);
    asb_push_int(s, 0);
}

static void api_487(asb_script_t *s)   /* [487] FUN_8c028c98  configure_and_spawn_race_markers (tentative, corrected) */
{
    /* DC: pops 6 ints, forwards them to FUN_8c0b0bac. CORRECTION/
     * EXTENSION: a prior pass stopped at "update up to 3 optional
     * lighting/scene parameters" (the 3 `!=-1`-gated writes into
     * `DAT_8c151b38`/`3c`/`40`) — traced the rest of the function this
     * round and found it does much more: those 3 globals are object-
     * TYPE ids, not lighting params, and they're immediately consumed
     * to **spawn** real objects via the confirmed generic spawner
     * (`FUN_8c09934a`) — 16 instances of type `DAT_8c151b38` into a
     * fixed 16-slot array, plus 1 instance each of types `DAT_8c151b3c`
     * and `DAT_8c151b40` — every spawned instance attached via
     * `FUN_8c0c69dc` to a bone/attach-point literally named `"Sunlight"`
     * (the same string this session's `API[501]` finding uses as a
     * *different* system's default light name — here it's reused as a
     * generic root/world attach-point name) and immediately hidden
     * (the confirmed `+3` visibility byte set to `0`). This is the
     * **allocator counterpart to `API[492]`'s `free_race_step_array`**
     * (self-caught earlier this round): `DAT_8c151b38`/`3c`/`40` sit
     * immediately after `DAT_8c151b34`, the very pointer `API[492]`
     * nulls out — together they read as "configure and spawn a race's
     * checkpoint/marker objects (16 numbered + 2 special), hidden until
     * needed." All 4 real corpus call sites are `LICENCE_A01`/`AA01`
     * (the confirmed bike-race licence-test minigame). Ground-truthed
     * via FUN_8c028c98/FUN_8c0b0bac/FUN_8c09934a (todo.md's "Block 2
     * deep pass, batch 8" find, substantially extended this round). No
     * such race-marker system exists on this port, so pop the 6 values
     * to keep the stack balanced (previous stub already did this
     * correctly — label-only/extension fix). */
    asb_pop_int(s);
    asb_pop_int(s);
    asb_pop_int(s);
    asb_pop_int(s);
    asb_pop_int(s);
    asb_pop_int(s);
}

static void api_488(asb_script_t *s)   /* [488] init_object_type_label (tentative) — FUN_8c028cf8 -> FUN_8c0b09e0 */
{
    /* DC: FUN_8c028cf8 is a thin 4-arg forwarder (pop order reversed, i.e.
     * stack top -> param_4) into FUN_8c0b09e0(obj_type_a, obj_type_b,
     * widget_tag_c, mirror_flag_d). That function looks up two object-type
     * IDs in the same object-type descriptor table _DAT_8c24dab8 that
     * API[55]/add_object_lod_level manages, and:
     *   - if mirror_flag_d != 0: builds a widget via the confirmed generic
     *     widget-creation call FUN_8c09934a tagged with mirror_flag_d, then
     *     loops over some geometry negating Y (a mirrored/flipped variant),
     *   - unconditionally builds another FUN_8c09934a widget tagged with
     *     widget_tag_c and attaches it via FUN_8c0c69dc with the literal
     *     string "Sunlight" (a lighting-attachment widget),
     *   - finally calls FUN_8c0af034 with the literal string "font_small"
     *     and fixed screen coordinates (50,180)-(540,200), border 7 —
     *     i.e. draws a text label, most likely an object name/debug
     *     nameplate tied to the two object-type IDs.
     * No return value. Ground-truthed via FUN_8c028cf8 + FUN_8c0b09e0.
     * Pop the 4 values (previous stub popped nothing — same bug class as
     * API[397] etc.). */
    asb_pop_int(s);
    asb_pop_int(s);
    asb_pop_int(s);
    asb_pop_int(s);
}

static void api_489(asb_script_t *s)   /* [489] FUN_8c028d3c  pop_int_discard_3 (confirmed) */
{
    /* DC: pops 1 int and discards it (bare statement, result unused,
     * effectively a no-op) — no return value. Ground-truthed via
     * FUN_8c028d3c. Pop the value (previous stub popped nothing — same
     * bug class as API[397] etc.). */
    asb_pop_int(s);
}

static void api_490(asb_script_t *s)   /* [490] FUN_8c028d52  init_jack_wade_entity -- was mislabeled "animation_op" */
{
    /* Real body (FUN_8c0b06e0) is nothing to do with animation. It
     * registers a named-entity slot literally called "JACK_WADE" (index
     * 0) into a generic table at DAT_8c151b34+0x2c (140-byte stride,
     * zeroed record, a flag byte set at +0x18, a sentinel INT_MAX written
     * at +0x6c -- plausibly a health/counter "not yet set" marker) via
     * FUN_8c0b0f30(name, index, flag), then seeds two fields on the
     * table's own header (DAT_8c151b34+0x14/+0xc) from a "current time"
     * call (FUN_8c0b1014 -> FUN_8c123b38) and that same value + 5000
     * (milliseconds? a 5-second timer/cooldown seed). Reads like
     * one-time player-entity bookkeeping setup, not an ongoing
     * per-frame operation -- "animation_op" had no basis in this. Takes
     * no parameters and returns nothing; the previous stub's push_int(0)
     * had no basis in the decompile either (the same stack-imbalance bug
     * class already found for API[397]/[399]/[415]/[444]); corrected to
     * a true no-op.
     *
     * Follow-up (2026-07-17, todo.md's "Checkpoint / autosave"
     * resolution): the DAT_8c151b34 table this writes into is the same
     * bike-race checkpoint record API[486] allocates. "JACK_WADE" here
     * is the player's own reserved checkpoint-0 slot (the race's start
     * line), and the +5000 field is that checkpoint's own countdown
     * deadline -- not a generic cooldown. Always called immediately
     * after API[486]/before API[492] in all 4 corpus hits
     * (LICENCE_A01/AA01/B01/C01.ASB). The +0x6c/+0x18 per-slot record
     * fields are shared with the generic slot layout FUN_8c0b0f30
     * zeroes for every checkpoint, still not traced further. */
    (void)s;
}

static void api_491(asb_script_t *s)   /* [491] FUN_8c028d70  Race_Setup */
{
    /* DC: pops 1 int (race_id), forwards it to FUN_8c0b07b8 —
     * hard-errors "Race Setup... called with unknown [race_id]",
     * indexes a table of race definitions, and iterates up to 16
     * checkpoint/marker entries per race, activating each as a marker
     * object. A genuine racing/checkpoint minigame subsystem, plausibly
     * the bike-chase sequences. Ground-truthed via FUN_8c028d70
     * (todo.md's "Block 2 deep pass, batch 3" find). No racing/
     * checkpoint subsystem exists on this port, so pop the race_id to
     * keep the stack balanced (previous stub popped nothing — same bug
     * class as API[397] etc.). */
    asb_pop_int(s);
}

static void api_492(asb_script_t *s)   /* [492] FUN_8c028d8c  free_race_step_array (tentative, corrected) */
{
    /* DC: takes no VM operand — sets `DAT_8c151b34 = 0`. CORRECTION: a
     * prior pass called this "an isolated flag ... no other reader
     * found" — re-checked this round and that's wrong on both counts:
     * `DAT_8c151b34` is dereferenced as a **pointer** by 10 other
     * functions (e.g. `FUN_8c0af6dc`: `piVar1 = DAT_8c151b34;
     * piVar8 = DAT_8c151b34 + param_1*0x23 + 0xb`, a 0x8c-byte-stride
     * indexed array access), all clustered in the `0x8c0af000`-
     * `0x8c0b1000` address range alongside the already-confirmed
     * "Ramirez's Spiders" boss-director/camera-shake functions
     * (`FUN_8c0b1424`/`FUN_8c0b12e8`/`FUN_8c0b3f6c`). So this is really
     * "free/null out a pointer to an allocated per-step record array"
     * — the exact allocator wasn't traced this pass, but given all 4
     * corpus call sites are `LICENCE_A03`/`LICENCE_AA03.ASB` (the same
     * bike-race licence-test minigame as the confirmed `CHECKPOINTS`
     * chain `API[486]`/`[490]`/`[491]`), this is plausibly a "free the
     * race/step-sequence data" cleanup call. **Allocator now found**
     * (later this same round): `API[487]`/`configure_and_spawn_race_
     * markers` spawns into `DAT_8c151b38`/`3c`/`40` — the 3 globals
     * immediately following this one's `DAT_8c151b34` — closing the
     * alloc/free pair. Ground-truthed via FUN_8c028d8c/FUN_8c0af6dc
     * (todo.md's "Block 2 deep pass, batch 25" find, correcting its
     * earlier flag framing). Correct empty shape already. */
    (void)s;
}

static void api_493(asb_script_t *s)   /* [493] FUN_8c028dec  noop_493 (confirmed) */
{
    /* DC: confirmed genuine no-op (empty function body, no params).
     * Ground-truthed via FUN_8c028dec — correct shape already. */
    (void)s;
}

static void api_494(asb_script_t *s)   /* [494] FUN_8c028df6  geometry_op */
{
    /* DC: pops 3 floats then 2 ints (5 total: FUN_8c0dc178 x3, then
     * FUN_8c0dc150 x2), forwards them to an untraced FUN_8c071150 (writes
     * a fixed record at DAT_8c2371d8..0x1f4 — plausibly a geometry/decal
     * placement request). No push at all. Ground-truthed via
     * FUN_8c028df6. Fixed a real stack-imbalance bug: the previous stub
     * popped nothing and pushed an ungrounded 0 — backwards on both
     * counts. */
    asb_pop_float(s); asb_pop_float(s); asb_pop_float(s);
    asb_pop_int(s); asb_pop_int(s);
}

static void api_495(asb_script_t *s)   /* [495] FUN_8c028e54  set_enemy_freeze_frames */
{
    /* DC: pops 1 int (a -1 maps to 99999999, i.e. "freeze indefinitely")
     * and writes DAT_8c14b0e8 — a confirmed real script-facing hitstop
     * control (see API[496] clear_enemy_freeze above). Ground-truthed
     * via FUN_8c028e54 (todo.md's "Block 2 deep pass, batch 25" find).
     * Pop shape already correct; the -1 sentinel translation and actual
     * freeze effect aren't implemented since no enemy-AI tick exists on
     * this port. */
    asb_pop_int(s);
}

static void api_496(asb_script_t *s)   /* [496] FUN_8c028e76  clear_enemy_freeze */
{
    /* DC: takes no VM operand — sets DAT_8c14b0e8 = 0, the counterpart
     * clear to API[495]'s set_enemy_freeze_frames(count). Confirmed
     * real script-facing hitstop control (traced to the main enemy
     * tick, FUN_8c0582f4: while DAT_8c14b0e8 > 0 every live enemy gets
     * a "frozen" flag set each frame). Ground-truthed via FUN_8c028e76
     * (todo.md's "Block 2 deep pass, batch 25" find). No enemy-AI tick
     * exists on this port to gate, so correct empty shape already. */
    (void)s;
}

static void api_497(asb_script_t *s)   /* [497] FUN_8c028f54  load_camera_animation */
{
    /* DC: pops 1 ref (a NAME string, e.g. "CAM_GAS_CUT11", not a raw
     * index despite the param name — confirmed by FUN_8c037828 passing
     * it straight into a path-string builder), forwards it to
     * FUN_8c037828 — the confirmed "CameraAnimation_N" pre-authored
     * scripted camera-path loader (hard-errors past 0x31/49 loaded
     * clips). Pushes 1 int result (a handle: the pre-increment load
     * count). Ground-truthed via FUN_8c028f54 (todo.md's "Block 2 deep
     * pass, batch 7" find). Follow-up (2026-07-17, todo.md's "Scripted
     * cinematic camera paths" resolution): opened the real files —
     * 45 real `.AOA` assets exist under HEADHUNTER\CAMERAANIMATION\,
     * but they use a completely different `CANI`-tagged sibling format
     * from character `.AOA` clips (dense Vec3-pair keyframes, not the
     * RLE `ANGL` scheme) — see docs/formats.md.
     *
     * 2026-07-25 update: IMPLEMENTED. The format is now parsed for real by
     * `src/cani_loader.c` (validated 41/41 byte-exact against every real
     * `CAMERAANIMATION` asset), so the previous "No scripted-camera-path
     * system exists on this port" claim no longer holds. This resolves the
     * path by name out of the current AHF archive — the same suffix-match
     * lookup `api_088` uses, since the DC's exact on-disc path prefix isn't
     * confirmed — parses it, and returns a real handle into a small
     * registry. Playback itself is a separate step (`cani_play_start()`);
     * the DC's own trigger for it has not been traced, and is most likely
     * the `.ACM` cutscene sequencer rather than another ASB API, so nothing
     * here starts a shot on its own.
     *
     * Handle convention matches the DC: it pushes the pre-increment load
     * count, i.e. handles start at 0 and rise. The DC hard-errors past 49
     * loaded clips; this keeps the same cap so a script that relies on the
     * limit behaves the same way. */
    const char *name = asb_pop_str(s);

    if (!name || !*name) { asb_push_int(s, -1); return; }
    if (g_cani_count >= CANI_REGISTRY_MAX) {
        fprintf(stderr, "[asb] load_camera_animation: registry full (%d), '%s' dropped\n",
                CANI_REGISTRY_MAX, name);
        asb_push_int(s, -1);
        return;
    }

    /* Already loaded? Return the existing handle rather than re-parsing —
     * several scripts load the same establishing shot repeatedly. */
    for (int i = 0; i < g_cani_count; i++) {
        if (strcasecmp(g_cani_names[i], name) == 0) { asb_push_int(s, i); return; }
    }

    char want[256];
    snprintf(want, sizeof(want), "%s.aoa", name);
    const char *found = NULL;
    int n = game_ahf_entry_count();
    int wlen = (int)strlen(want);
    for (int i = 0; i < n; i++) {
        const char *p = game_ahf_entry_path(i);
        if (!p) continue;
        int plen = (int)strlen(p);
        if (plen >= wlen && strcasecmp(p + plen - wlen, want) == 0) { found = p; break; }
    }
    if (!found) {
        fprintf(stderr, "[asb] load_camera_animation: '%s' not in current AHF\n", want);
        asb_push_int(s, -1);
        return;
    }

    if (!game_ahf_find_entry(found)) {
        fprintf(stderr, "[asb] load_camera_animation: '%s' unreadable\n", found);
        asb_push_int(s, -1);
        return;
    }
    const void *data = game_ahf_entry_data();
    int         size = game_ahf_entry_size();
    if (!data || size <= 0) {
        fprintf(stderr, "[asb] load_camera_animation: '%s' empty\n", found);
        asb_push_int(s, -1);
        return;
    }

    int handle = g_cani_count;
    int ret = cani_parse_memory((const uint8_t *)data, size, found, &g_cani_paths[handle]);
    if (ret != 0) {
        fprintf(stderr, "[asb] load_camera_animation: parse of '%s' failed (%d)\n", found, ret);
        asb_push_int(s, -1);
        return;
    }
    snprintf(g_cani_names[handle], sizeof(g_cani_names[handle]), "%s", name);
    g_cani_count++;
    fprintf(stderr, "[asb] load_camera_animation: '%s' -> handle %d (%d blocks)\n",
            name, handle, g_cani_paths[handle].block_count);
    asb_push_int(s, handle);
}

static void api_498(asb_script_t *s)   /* [498] FUN_8c028f88  set_global_8c1488d0 (tentative, low confidence) */
{
    /* DC: pops 1 int, stores it into a trivial global (DAT_8c1488d0)
     * with no traced reader. Ground-truthed via FUN_8c028f88. Pop the
     * value (previous stub popped nothing — same bug class as
     * API[397] etc.); nothing to store it into since no consumer of
     * that global has been found. */
    asb_pop_int(s);
}

static void api_499(asb_script_t *s)   /* [499] FUN_8c028ed8  init_sewer_rats(count) */
{
    /* Completing a trace left "untraced": FUN_8c0b7080 allocates a
     * count-sized pool of 0x48-byte "Sewer Rat" enemy records and loads
     * its 4-clip animation table (Sewer_Rat_Walk/Standup/Shot/Dead).
     * Hard-errors "Only call Rats_Initialize once please" if called
     * twice -- a one-shot subsystem init. Ground-truthed via
     * FUN_8c028ed8/FUN_8c0b7080. No enemy-pool system exists on this
     * port, so pop the value to keep the stack balanced (previous stub
     * popped nothing — same bug class as API[397] etc.). */
    asb_pop_int(s);
}

static void api_500(asb_script_t *s)   /* [500] FUN_8c028e94  spawn_sewer_rats(count, x, y, z) */
{
    /* Completing a trace left "untraced": FUN_8c0b7194 spawns `count`
     * rat instances at position (x,y,z) into the pool init_sewer_rats
     * (API[499]) pre-allocated, hard-erroring "Not enough rats
     * allocated" if the pool is exhausted -- creates each rat's object/
     * animation-node via the confirmed generic object-creation call
     * FUN_8c0992fc and attaches "Sunlight" lighting. Ground-truthed via
     * FUN_8c028e94/FUN_8c0b7194. No enemy-pool system exists on this
     * port, so pop the 4 values to keep the stack balanced (previous
     * stub popped nothing — same bug class as API[397] etc.). */
    asb_pop_int(s);
    asb_pop_int(s);
    asb_pop_int(s);
    asb_pop_int(s);
}

static void api_501(asb_script_t *s)   /* [501] FUN_8c028efc  set_default_light_for_spawned_objects(name, value) */
{
    /* "(tentative)" dropped 2026-07-31, and the parameter it could not
     * disambiguate is now settled by a consumer rather than by guessing.
     *
     * FUN_8c0b7bc4 does two stores. Disassembled rather than read from
     * the decompiler, since the FP argument is the usual CONCAT44 noise:
     *
     *     mov.l @(4,r15),r5      ; r5 = src = the popped name ref
     *     mov.l 0x8c0b7bf8,r4    ; r4 = dst = 0x8c151c38
     *     jsr   FUN_8c1247d4     ; -> FUN_8c124018, the confirmed strcpy
     *     mov.l 0x8c0b7c00,r3    ; r3 = 0x8c151c6c
     *     fmov.s fr0,@r3         ; the popped float
     *
     * So the name is copied INTO `0x8c151c38` (the buffer's ROM-image
     * content is the literal "Sunlight", which is its default, not its
     * only value) and the float into `0x8c151c6c`.
     *
     * What reads them settles the meaning: FUN_8c0b7194, the sewer-rat
     * pool spawner (see API[502]; identified by its own error string
     * "Not enough rats allocated"), loads exactly these two globals and
     * calls
     *
     *     FUN_8c0c69dc(rat_handle, s_Sunlight_8c151c38, <DAT_8c151c6c>)
     *
     * on every rat it creates -- the same named-light binder API[24]
     * calls per object and API[107] calls per crowd NPC. That makes
     * this pair the **default light applied to objects the engine
     * spawns itself**, and the float API[24]'s intensity/blend value,
     * not a time-of-day angle.
     *
     * The corpus agrees: all 7 arguments at 7 sites in 7 scripts are
     * `SunLight` (3), `Sunlight_inside` (2), `Sunlight` (2) -- names out
     * of API[24]'s own 0x7c-stride light table, including the
     * `Sunlight_inside` that only makes sense as a light.
     *
     * Three tiers of one system, then: API[24] one object, API[107] the
     * whole crowd, API[501] the default for anything spawned later.
     *
     * Caveat: `DAT_8c151c6c`'s adjacent word (`0x8c151c70`) is set to
     * 1/0 by FUN_8c0c0d4c, so it is a separate flag rather than the
     * upper half of a double -- do not fold the two together.
     *
     * Not implemented, for API[24]'s reason (no per-object light
     * binding on this port); popping keeps the stack balanced. */
    asb_pop_float(s);           /* intensity/blend -> 0x8c151c6c */
    asb_pop_ref(s);             /* light name      -> 0x8c151c38 */
}

static void api_502(asb_script_t *s)   /* [502] on_rat_shot (tentative) — FUN_8c028f30 -> FUN_8c0b7be4 (now traced) */
{
    /* DC: pops 1 int (rat object handle), forwards to FUN_8c0b7be4
     * (previously untraced), which operates on the confirmed **Sewer Rat
     * creature pool** (real strings recovered next to its init function:
     * "Sewer_Rat", "Sewer_Rat_Walk"/"_Standup"/"_Shot"/"_Dead",
     * "Not enough rats allocated", "Only call Rats_Initialize once...").
     * Scans the pool (`_DAT_8c25c210`, 0x48 stride, count `DAT_8c151c30`)
     * for the entry whose handle field (+4) matches the popped value; if
     * found and not already in the Shot(2)/Dead(3) state, bumps a global
     * hit counter (`_DAT_8c2388e4`), sets the rat's state to `2`
     * ("Shot", matching the confirmed Walk/Standup/Shot/Dead animation
     * indices 0-3), arms a 21-frame reaction timer, plays the
     * "Sewer_Rat_Shot" animation via the confirmed anim-state dispatcher
     * (FUN_8c0ca634), and copies from the confirmed tracked hero-
     * position globals (`DAT_8c2e1a64`) -- plausibly for a hit-reaction
     * flee/facing direction. Regardless of whether a match was found,
     * always does ambient-sound-queue housekeeping via the confirmed
     * effect-spawn primitive (FUN_8c0d6462). Call-argument note: the
     * wrapper pops only 1 int but the callee's body actively uses what
     * Ghidra shows as 2 params -- the same call/formal-param-count
     * mismatch seen project-wide on this trampoline style; functionally
     * the popped value clearly drives the "find by handle" match logic.
     * Concentrated in DSO_RATS.ASB. Ground-truthed via FUN_8c028f30/
     * FUN_8c0b7be4/FUN_8c0ca634. No Sewer Rat creature system exists on
     * this port, so pop the value to keep the stack balanced (previous
     * stub popped nothing — same bug class as API[397] etc.). */
    asb_pop_int(s);
}

static void api_503(asb_script_t *s)   /* [503] FUN_8c028fa8  broadcast_blend_frame(unused, frame_value) (tentative) */
{
    /* DC: pops 2 ints, forwards to FUN_8c11483e — now traced: only the
     * 2nd popped value functionally matters (`frame_index = value-10`,
     * a magic offset); the 1st is passed through to the callee but
     * never read there. Walks 2 separate global lists — a generic
     * `_DAT_8c2d3030`/`_DAT_8c2d3034` object array (entries gated on a
     * status byte `==0` plus a nonzero `+0x4c` field) and, separately,
     * every `type==3` entry on the confirmed 2D-widget push-stack
     * (`DAT_8c270df8`, recursing into each entry's own sub-list) — and
     * for each match copies one "row" (`frame_index`) of `count` u32s
     * out of a `{count, data[]}` blend/keyframe-style buffer
     * (`FUN_8c1147f0`) into the entry's own per-instance buffer. Reads
     * as a global "broadcast blend/keyframe frame N to every registered
     * receiver" call, applying to both generic objects and UI widgets
     * — plausibly a shared palette-swap, morph-target, or animation-
     * curve-sampling mechanism, not disambiguated. 7 real corpus call
     * sites e.g. `S27_HQ_1.ASB`/`S27_HQ_2_AS.ASB`. Ground-truthed via
     * FUN_8c028fa8/FUN_8c11483e/FUN_8c1147f0. No such broadcast system
     * exists on this port, so pop the 2 values (previous stub already
     * did this correctly — label-only fix). */
    asb_pop_int(s);
    asb_pop_int(s);
}

/* The runtime static-light table -- API[504] registers a prop's own lights
 * into it, API[505] removes them again.
 *
 * DC shape: two parallel arrays with a shared count (`DAT_8c14b0a8`), a
 * 0x7c-byte record array at 0x8c23404c and an 8-byte owning-handle array at
 * 0x8c233eb8. Removal walks them for a slot whose flag word is 0 and whose
 * handle matches, shifts the rest down and decrements -- looping, so an object
 * that registered several lights loses all of them.
 *
 * THE CAP IS THE ENGINE'S, not a guess: the per-frame consumer FUN_8c0c7216
 * errors out with a literal "ERROR: More then 32 statics lig[hts]" string.
 * Exceeding it here would diverge from the original silently, so the same 32
 * applies and an overflow says so once.
 *
 * Where the light data comes from: the object's own model. 13 distinct .AOB
 * files carry LGTS blocks -- the explosion flashes (GRENADEEXPLOSIONLIGHT,
 * DSO_BARREL_EXPLOSION_LIGHT, FUELPUMPEXPLOSIONLIGHT), CHECKPOINT, the VR
 * door lights -- and aob_loader.c now parses them into AOBModel.lights. */
/* A tiny cache of light-only FX models. See api_504 for why it exists.
 * Bounded and never evicted: only 13 distinct .AOB files in the whole corpus
 * carry LGTS, so 8 slots cover any single level with room to spare. */
static struct { char path[160]; AOBModel *model; } g_fx_models[8];
static int g_fx_model_count = 0;

static const AOBModel *asb_fx_model_for(const char *path)
{
    for (int i = 0; i < g_fx_model_count; i++)
        if (strcasecmp(g_fx_models[i].path, path) == 0) return g_fx_models[i].model;
    if (g_fx_model_count >= (int)(sizeof(g_fx_models) / sizeof(g_fx_models[0])))
        return NULL;

    /* Resolve by SUFFIX, not by the name as given. The object carries
     * "OBJECT\FX\Foo.AOB" while the archive stores
     * "HEADHUNTER\OBJECT\FX\FOO.AOB" -- the same prefix mismatch that once
     * silently limited Jack to a single animation clip. */
    const char *entry = NULL;
    int plen = (int)strlen(path);
    int n = game_ahf_entry_count();
    for (int i = 0; i < n; i++) {
        const char *e = game_ahf_entry_path(i);
        if (!e) continue;
        int elen = (int)strlen(e);
        if (elen >= plen && strcasecmp(e + elen - plen, path) == 0) { entry = e; break; }
    }

    /* Read the LGTS blocks straight out of the entry rather than going
     * through aob_load(). These files are 300-odd bytes and carry no
     * geometry at all -- FUELPUMPEXPLOSIONLIGHT.AOB is 325 bytes -- so the
     * full model loader has nothing to build and rejects them. What is
     * wanted here is only the lights. */
    AOBModel *m = NULL;
    if (entry && game_ahf_find_entry(entry)) {
        const uint8_t *d = (const uint8_t *)game_ahf_entry_data();
        int sz = game_ahf_entry_size();
        if (d && sz > 4) {
            m = (AOBModel *)calloc(1, sizeof(AOBModel));
            for (int o = 0; m && o + 4 <= sz && m->light_count < AOB_MAX_LIGHTS; o++) {
                if (memcmp(d + o, "LGTS", 4) != 0) continue;
                AswLight l;
                int next = lgts_parse_block(d, o + 4, sz, &l);
                if (next <= o + 4) continue;
                AobLight *dst = &m->lights[m->light_count++];
                dst->type = l.type;
                memcpy(dst->pos, l.pos, sizeof(dst->pos));
                memcpy(dst->dir, l.dir, sizeof(dst->dir));
                memcpy(dst->colour, l.colour, sizeof(dst->colour));
                dst->hotspot   = l.hotspot;
                dst->falloff   = l.falloff;
                dst->intensity = l.intensity;
                dst->far_start = l.far_start;
                dst->far_end   = l.far_end;
                dst->near_end  = l.near_end;
                o = next - 1;
            }
            if (m && m->light_count == 0) { free(m); m = NULL; }
        }
    }
    if (!m)
        fprintf(stderr, "[asb] static lights: no lights in '%s' (archive '%s')\n",
                path, game_ahf_get_name() ? game_ahf_get_name() : "?");
    /* A failed load is cached as NULL on purpose: without that, a script
     * asking 312 times for a model that is not there re-reads it 312 times. */
    snprintf(g_fx_models[g_fx_model_count].path,
             sizeof(g_fx_models[0].path), "%s", path);
    g_fx_models[g_fx_model_count].model = m;
    g_fx_model_count++;
    return m;
}

#define ASB_STATIC_LIGHTS_MAX 32

typedef struct {
    int      owner;      /* objman slot that registered it */
    AobLight light;      /* a copy: the model may be evicted from the cache */
    float    world[3];   /* light position in world space at registration */
} AsbStaticLight;

static AsbStaticLight g_static_lights[ASB_STATIC_LIGHTS_MAX];
static int            g_static_light_count = 0;

void asb_static_lights_reset(void)
{
    memset(g_static_lights, 0, sizeof(g_static_lights));
    g_static_light_count = 0;
}

int asb_static_light_count(void) { return g_static_light_count; }

const AobLight *asb_static_light_at(int i, float out_world[3])
{
    if (i < 0 || i >= g_static_light_count) return NULL;
    if (out_world) {
        out_world[0] = g_static_lights[i].world[0];
        out_world[1] = g_static_lights[i].world[1];
        out_world[2] = g_static_lights[i].world[2];
    }
    return &g_static_lights[i].light;
}

static void api_504(asb_script_t *s)   /* [504] FUN_8c028fd8  spawn_static_lights_from_object(object_handle) (tentative) */
{
    /* DC: pops 1 int (object handle), forwards `(handle,
     * *(handle+4))` to FUN_8c0559ae — the exact "add/register
     * counterpart" function `API[505]`/`remove_static_light`'s own
     * comment already named but left untraced. Now traced: it walks a
     * name-pointer list at `*(handle+4)` (count `*(ushort*)(handle+6)`
     * — a model's embedded sub-record list, plausibly light-attachment
     * markers named with a reserved `\x01` prefix byte used as the
     * filter test), and for each matching entry registers a new slot in
     * the SAME confirmed 32-slot static-light table `API[505]` already
     * ground-truthed (`DAT_8c14b0a8` count, `0x8c233eb8` 8-byte-stride
     * owning-handle array, `0x8c23404c` 0x7c-byte-stride record array,
     * `+0xd4` intensity/color field seeded from `DAT_8c14a218`). This
     * makes `API[504]` the create-side sibling of `API[505]`'s remove:
     * "spawn this object's attached static lights" / "despawn them".
     * 10 real corpus call sites across DSO_BARREL/DSO_WOODBOX1/
     * DSO_WOODBOX2 (same explosive/breakable-prop script family as
     * API[505]'s 30 sites) — consistent with "light up this prop's fire/
     * glow points once triggered, remove them once destroyed." Ground-
     * truthed via FUN_8c028fd8/FUN_8c0559ae.
     *
     * IMPLEMENTED 2026-08-19 (todo.md (271)).  "No static-light system
     * exists on this port" is retracted -- g_static_lights above is that
     * table, and aob_loader.c now reads the LGTS blocks the DC scans for.
     *
     * The DC filters the model's sub-record list on a reserved `\x01`
     * name prefix; this port takes the model's parsed LGTS blocks
     * directly, which is the same set by a different route -- those
     * blocks ARE the light sub-records. Positions are baked to world
     * space at registration, because the DC's table stores a resolved
     * position and a prop that explodes does not then move. */
    int handle = asb_pop_int(s);
    GameObject *obj = asb_resolve_obj(handle);
    if (!obj) return;

    /* These objects arrive WITHOUT a loaded model: the scripts spawn e.g.
     * "OBJECT\FX\FuelPumpExplosionLight.AOB" purely to carry lights, and
     * nothing on this port needs its geometry, so nothing loaded it. The
     * object's name is the archive path, so the LGTS blocks can be read on
     * demand -- which is all this API wants from the model.
     *
     * The parsed model is kept in a small cache rather than re-read per call:
     * S22_GS alone calls this 312 times in 16 seconds, and the same handful of
     * FX models answer all of them. */
    const AOBModel *model = obj->aob_model;
    if (!model && obj->name[0])
        model = asb_fx_model_for(obj->name);
    if (!model) return;

    int added = 0;
    for (int i = 0; i < model->light_count; i++) {
        if (g_static_light_count >= ASB_STATIC_LIGHTS_MAX) {
            static int warned = 0;
            if (!warned++)
                fprintf(stderr, "[asb] static lights: more than %d, the DC errors "
                        "out here (\"More then 32 statics lights\")\n",
                        ASB_STATIC_LIGHTS_MAX);
            break;
        }
        const AobLight *src = &model->lights[i];
        AsbStaticLight *dst = &g_static_lights[g_static_light_count++];
        dst->owner = handle;
        dst->light = *src;
        dst->world[0] = obj->pos[0] + src->pos[0];
        dst->world[1] = obj->pos[1] + src->pos[1];
        dst->world[2] = obj->pos[2] + src->pos[2];
        added++;
    }
    if (added) {
        fprintf(stderr, "[asb] static lights: +%d from object %d ('%s'), %d live\n",
                added, handle, obj->name, g_static_light_count);

        /* Report the light's own contribution at its own position, which is
         * what tells you the registry reached the shading model.
         *
         * An earlier version of this probe compared the shaded colour with
         * and without the registry and printed "NO EFFECT" when they matched.
         * That was wrong: the ROM's reduction takes the MAXIMUM over the
         * accepted lights, never a sum, so a newly registered light changes
         * nothing wherever one of the level's own 19 lights already wins --
         * which is most places. The comparison measured the probe position,
         * not the wiring. What actually settles it is that the light reaches
         * the gather at all with a positive scalar. */
        if (g_static_light_count > 0) {
            static int probed = 0;
            if (!probed++) {
                float w[3];
                const AobLight *l = asb_static_light_at(g_static_light_count - 1, w);
                if (l)
                    fprintf(stderr, "[asb] static light: type=%d colour=(%.2f,%.2f,%.2f) "
                            "intensity=%.2f range=%.0f..%.0f at (%.0f,%.0f,%.0f)\n",
                            l->type, (double)l->colour[0], (double)l->colour[1],
                            (double)l->colour[2], (double)l->intensity,
                            (double)l->far_start, (double)l->far_end,
                            (double)w[0], (double)w[1], (double)w[2]);
            }
        }
    }
}

static void api_505(asb_script_t *s)   /* [505] FUN_8c029000  remove_static_light (tentative) */
{
    /* DC: pops 1 int (object handle), forwards to FUN_8c055e24(handle,
     * handle), no return value. FUN_8c055e24 walks a fixed-count array
     * (count global DAT_8c14b0a8) of two parallel tables -- a 0x7c-byte-
     * stride record array at 0x8c23404c and an 8-byte-stride "owning
     * object handle" array at 0x8c233eb8 -- for a slot whose flag word
     * is 0 and whose handle matches the popped value, then removes it
     * (shift-down + decrement count), looping to catch duplicates. This
     * is the engine's static-light registration table: its per-frame
     * consumer FUN_8c0c7216 (vertex-lighting accumulation) iterates the
     * same 0x8c23404c/0x8c233eb8 pair and, on overflow, calls an error
     * function with a literal "ERROR: More then 32 statics lig[ht/s]..."
     * string -- confirming a hard cap of 32 static lights. Sibling
     * FUN_8c0559ae is the add/register counterpart (scans a model's
     * embedded light sub-records); FUN_8c055ad0 is an update-position-by-
     * handle counterpart. All 30 real corpus call sites (across 10
     * scripts) are exclusively DSO_* explosive-prop scripts (DSO_BARREL,
     * DSO_FUELPUMP, DSO_GAS_BIKE/2, DSO_CAR_EXPLOSION1) -- consistent
     * with "remove this prop's fire/glow static light once destroyed."
     * Ground-truthed via FUN_8c029000/FUN_8c055e24/FUN_8c0c7216.
     *
     * IMPLEMENTED 2026-08-19 (todo.md (271)).  Removes every entry this
     * object registered, matching the DC's own loop-until-no-match --
     * a prop whose model carries several lights loses all of them. */
    int handle = asb_pop_int(s);
    int removed = 0;
    for (int i = 0; i < g_static_light_count; ) {
        if (g_static_lights[i].owner == handle) {
            for (int k = i; k < g_static_light_count - 1; k++)
                g_static_lights[k] = g_static_lights[k + 1];
            g_static_light_count--;
            removed++;
        } else {
            i++;
        }
    }
    if (removed)
        fprintf(stderr, "[asb] static lights: -%d from object %d, %d live\n",
                removed, handle, g_static_light_count);
}

static void api_506(asb_script_t *s)   /* [506] FUN_8c029028  start_camera_shake */
{
    /* DC: pops 5 ints (magnitude_x, magnitude_y, ramp_up_frames,
     * sustain_frames, ramp_down_frames) and forwards to
     * FUN_8c038ab8, which just stages them into 5 fixed globals
     * (`DAT_8c1488e0`-`f4`) plus resets a frame counter and arms a
     * 3-phase state machine (`DAT_8c1488f8 = 1`). The real per-frame
     * consumer, `FUN_8c038b10` (called unconditionally from the
     * top-level game loop, confirmed via the same camera-slot-0 base
     * `&DAT_8c2051d0` this project's captured-camera-sequence
     * investigation already ground-truthed), is a genuine **camera-
     * shake effect with a real attack/sustain/release envelope**:
     * phase 1 ramps the jitter magnitude up linearly as the frame
     * counter approaches `ramp_up_frames`, phase 2 holds it at full
     * magnitude until `sustain_frames`, phase 3 ramps it back down to
     * `0` by `ramp_down_frames` (then disarms, `DAT_8c1488f8 = 0`).
     * Each frame it subtracts the *previous* jitter offset from the
     * active camera's position fields, rolls a *new* random offset in
     * `[0, current_magnitude)` via the confirmed RNG (`FUN_8c0b6cc4`,
     * see `API[48]`/`random_int` above -- this port's `api_048` now
     * implements that same primitive for real), and adds the new
     * offset back in -- i.e. real random camera-position jitter,
     * amplitude-enveloped over the effect's lifetime. **100 real
     * corpus call sites across 100 different scripts** -- a striking
     * 1:1 ratio, consistent with "trigger a camera shake" being a
     * one-shot per-script effect call (explosions, impacts, etc.), not
     * a per-frame poll. Ground-truthed via FUN_8c029028/FUN_8c038ab8/
     * FUN_8c038b10.
     *
     * 2026-07-24 update: IMPLEMENTED. This port's camera
     * (`sdk/impl/camera.c`) already had a working sine/cosine jitter
     * applicator gated on `shake_intensity`/`shake_speed` -- both
     * fields existed and were checked every frame in `camera_update`,
     * but nothing anywhere ever wrote to them (dead fields, same class
     * of gap as `OBJ_FLAG_VISIBLE` was for `hide_object`). Added a
     * small envelope state to `Camera` (`shake_active`/
     * `shake_elapsed_frames`/`shake_magnitude`/`shake_ramp_up_frames`/
     * `shake_sustain_frames`/`shake_ramp_down_frames`) and a matching
     * attack/sustain/release ramp in `camera_update` that drives
     * `shake_intensity` each frame from it -- a close equivalent of
     * the real 3-phase envelope above, not a byte-exact port (
     * `FUN_8c038b10`'s own per-frame math wasn't hand-decoded, too much
     * FPU-paired-single noise; `shake_speed` is a chosen constant since
     * the DC call itself doesn't pass a frequency argument). This API
     * just stages the request: pops the 5 values (real pop order
     * confirmed via `FUN_8c029028`/`FUN_8c038ab8`: last-popped is
     * `magnitude_x`, matching that function's `param_1`/`DAT_8c1488e0`)
     * and arms the active camera's envelope. `magnitude_x`/`_y` are
     * averaged into one combined magnitude (the existing jitter
     * applicator only ever used a single shared intensity for both
     * axes); the DC-to-world-unit scale for the raw magnitude values
     * isn't verified, so a conservative fixed divisor is applied --
     * flagged as a guess, not ground-truthed. */
    int ramp_down = asb_pop_int(s);
    int sustain   = asb_pop_int(s);
    int ramp_up   = asb_pop_int(s);
    int mag_y     = asb_pop_int(s);
    int mag_x     = asb_pop_int(s);

    Camera *cam = camera_get_active();
    if (cam) {
        cam->shake_active            = 1;
        cam->shake_elapsed_frames    = 0;
        cam->shake_magnitude         = ((float)mag_x + (float)mag_y) * 0.5f / 100.0f;
        cam->shake_ramp_up_frames    = ramp_up;
        cam->shake_sustain_frames    = sustain;
        cam->shake_ramp_down_frames  = ramp_down;
    }
}

/* Shared by API[507]/[508]: (1 << bit_idx), matching the DC's SH4 `shld`-
 * style handling of negative shift amounts (used there for bit indices
 * counted from the top). Guards the shift-by-32 edge case, which would be
 * UB in C, and returns 0 for it (mirrors the hardware "shifted fully out"
 * result). */
static uint32_t asb_bit_mask(int32_t bit_idx)
{
    if (bit_idx < 0) {
        uint32_t shift = (~(uint32_t)bit_idx & 0x1f) + 1;
        return (shift >= 32) ? 0 : (1u >> shift);
    }
    return 1u << ((uint32_t)bit_idx & 0x1f);
}

static void api_507(asb_script_t *s)   /* [507] FUN_8c029288  test_bit */
{
    int32_t bit_idx = asb_pop_int(s);
    int32_t value   = asb_pop_int(s);
    asb_push_int(s, (asb_bit_mask(bit_idx) & (uint32_t)value) != 0);
}

static void api_508(asb_script_t *s)   /* [508] FUN_8c0292cc  set_bit */
{
    int32_t bit_idx = asb_pop_int(s);
    int32_t value   = asb_pop_int(s);
    asb_push_int(s, (int32_t)(asb_bit_mask(bit_idx) | (uint32_t)value));
}

static void api_509(asb_script_t *s)   /* [509] FUN_8c029308  test_flag_bit */
{
    /* DC: pops (bit_idx, flag_id), reads the flag's current value via
     * an untraced FUN_8c07107e (a different, DC-only numbered-flag
     * storage from this port's g_asb_flags[]/API[272]/[273] — same
     * unmodeled storage already flagged for API[274]/[275]), bit-tests
     * it, pushes the bool result. Ground-truthed via FUN_8c029308
     * (todo.md's "Block 2 deep pass, batch 25" find). Pop the 2 values
     * and push a 0 sentinel (previous stub did neither — same bug
     * class as API[397] etc.).
     *
     * IMPLEMENTED 2026-07-29 — FUN_8c07107e is no longer untraced; it is
     * the numbered scalar-flag table API[274]/[275] share (see the block
     * near g_asb_flags). First pop is the bit index, second the id. */
    uint32_t mask = asb_flag_bit_mask(asb_pop_int(s));
    asb_push_int(s, (mask & (uint32_t)asb_numbered_flag_get(asb_pop_int(s))) != 0);
}

static void api_510(asb_script_t *s)   /* [510] FUN_8c02935c  set_flag_bit */
{
    /* DC: pops (bit_idx, flag_id), reads via the same untraced
     * FUN_8c07107e as API[509] above, ORs the bit in, writes back via
     * FUN_8c071064 — the write-side counterpart. Ground-truthed via
     * FUN_8c02935c. Pop the 2 values (previous stub popped nothing —
     * same bug class as API[397] etc.).
     *
     * IMPLEMENTED 2026-07-29. Note it only ever ORs: there is no
     * clear-bit sibling anywhere in the table, so a bit set here stays
     * set until API[275] overwrites the whole byte. */
    uint32_t mask = asb_flag_bit_mask(asb_pop_int(s));
    int id = asb_pop_int(s);
    asb_numbered_flag_set(id, asb_numbered_flag_get(id) | (int)mask);
}

static void api_511(asb_script_t *s)   /* [511] FUN_8c0293ac  init_race_gate_ui */
{
    /* DC: takes no VM operand — forwards the calling script's own
     * pointer into FUN_8c0c96e4 (the "Gate_" resource loader), which
     * spawns gate_back plus 24 "indicator" UI objects and loads 4
     * bike-specific checkpoint audio cues (Bike_RSCHECKL_Loop/P/F/B,
     * "RSCHECK" = Race-Setup-Checkpoint) — the race-gate UI and
     * checkpoint-audio system for the motorcycle race minigame, tying
     * Race_Setup's per-race checkpoint data to on-screen markers and
     * sound cues. Ground-truthed via FUN_8c0293ac (todo.md's "Block 2
     * deep pass, batch 4" find). No racing minigame UI/audio exists on
     * this port, so there's nothing to spawn — correct empty shape
     * already. */
    (void)s;
}

static void api_512(asb_script_t *s)   /* [512] FUN_8c0293c4  set_bike_ik_target(x,y,z,idx) (tentative) */
{
    /* DC: pops 3 floats + 1 int, sets flag DAT_8c151d18 = 1 and performs
     * a transform computation writing into _DAT_8c2e1680 — the same IK/
     * physics-target vector field already identified at API[210]/
     * FUN_8c044854, address-adjacent to the bike-vehicle cluster;
     * plausibly a bike-related IK/position-target setter, not confirmed
     * further. Ground-truthed via FUN_8c0293c4 (todo.md's "Block 2 deep
     * pass, batch 25" find). No IK/vehicle system exists on this port,
     * so pop the 4 values to keep the stack balanced (previous stub
     * popped nothing — same bug class as API[397] etc.). */
    asb_pop_float(s);
    asb_pop_float(s);
    asb_pop_float(s);
    asb_pop_int(s);
}

static void api_513(asb_script_t *s)   /* [513] FUN_8c02942c  clear_bike_ik_flag */
{
    /* DC: takes no VM operand — sets DAT_8c151d18 = 0, the confirmed
     * clear counterpart to the flag set by API[512] (and internally by
     * FUN_8c0ca04c) — an IK/physics-target "dirty"/"active" flag for
     * the bike-adjacent transform system. Ground-truthed via
     * FUN_8c02942c (todo.md's "Block 2 deep pass, batch 26" find). No
     * bike/vehicle system exists on this port, so correct empty shape
     * already. */
    (void)s;
}

static void api_514(asb_script_t *s)   /* [514] FUN_8c02943c  npc_state_op */
{
    /* DC: pops 1 int (object ref), forwards it to FUN_8c0c989c, which
     * reads the object's position, spawns a visual effect there, and
     * fires the same animation-transition helper (target 0) already
     * found driving the death/dying pipeline — plausibly a hit-reaction/
     * state-change trigger (per todo.md, lending some support to the
     * existing label). Ground-truthed via FUN_8c02943c. Neither the
     * visual-effect spawn nor the animation-transition mechanism is
     * modeled on this port, so pop the ref to keep the stack balanced
     * (previous stub popped nothing — same bug class as API[397] etc.). */
    asb_pop_int(s);
}

static void api_515(asb_script_t *s)   /* [515] FUN_8c029468  play_cue_and_transition_animation(object) */
{
    /* DC: pops 1 int (an object ref), forwards to FUN_8c0c98f4, which fetches
     * the object's live position (FUN_8c09aeb2), plays a positional cue
     * sound/effect there (FUN_8c0d5de8), then calls FUN_8c0204e8(object, 1).
     *
     * RELABELLED 2026-08-12 (todo.md (181)) -- was
     * "play_cue_and_pathfind_to_node1", asserting FUN_8c0204e8 to be "the
     * confirmed real graph-traversal/pathfinder over the already-documented AGD
     * PATH waypoint-graph shape". It is not: FUN_8c0204e8 walks the `.AAD`
     * manifest's `STAT` per-clip adjacency graph at obj_type_desc+0x44, i.e. it
     * routes an animation blend between clips. See api_081 for the full
     * argument, and api_174, which had the correct reading all along.
     *
     * So this reads as "play a cue at this object and start transitioning its
     * animation toward clip 1" -- consistent with the ActionPoint-gated prop
     * sequences it is called from.
     *
     * Ground-truthed via FUN_8c029468/FUN_8c0c98f4/FUN_8c0204e8.
     *
     * HALF-IMPLEMENTED 2026-08-19 (todo.md (258)).  The cue half is now
     * real; the animation half still is not, because this port has no
     * blend graph.  Both halves were traced further this pass, and the
     * cue turns out to be a **named, shipped sound**, not an abstract
     * "effect":
     *
     *   FUN_8c0c98f4 passes `_DAT_8c270df4` to FUN_8c0d5de8 as the sound
     *   handle.  That global has exactly one writer in the whole ROM
     *   (verified with tools/find_writers.py, all three write shapes):
     *   FUN_8c0c96e4 sets it from `FUN_8c0d4c06("Bike_RSCHECKB")`,
     *   alongside three siblings built the same way -- Bike_RSCHECKP,
     *   Bike_RSCHECKF and Bike_RSCHECKL_Loop.  All four exist on disk as
     *   `assets/S14_AP_OUT/SAMPLES/BIKE/RSCHECK{B,P,F,L_LOOP}.ADP`.
     *
     * That places this API in the **bike-race checkpoint** cluster, which
     * also explains its corpus profile: 231 calls but only 22 scripts,
     * heavily the licence-test courses.
     *
     * The three float constants Ghidra mangles into CONCAT44 pairs were
     * read straight out of the ROM literal pool at 0x8c0c994c..0x8c0c9954:
     * **1500, 500, 0.5** (the 4th word in that pool is not a float at all,
     * it is the address 0x8c270df4 itself).  Mapping them onto this port's
     * (ref_dist, max_dist, gain) is inference, not proof -- but 0.5 cannot
     * be a radius and 1500 > 500, so the assignment below is the only one
     * that type-checks. */
    int handle = asb_pop_int(s);
    GameObject *obj = asb_resolve_obj(handle);
    if (!obj) return;
    pos_audio_emitter_start("Bike_RSCHECKB",
                            obj->pos[0], obj->pos[1], obj->pos[2],
                            500.0f, 1500.0f, 0.5f, 0, 1);
}

static void api_516(asb_script_t *s)   /* [516] FUN_8c029490  bike_control_1 */
{
    /* DC: pops (ref, int, 3 floats, int) — 6 values — forwards them
     * (after a transform-refresh utility call) to FUN_8c0ca1b8, one of
     * 4 bike vehicle control entry points (516-519) in the same tight
     * address cluster as the bike-init (API[215]), wheel-physics
     * (API[410]/[411]), and IK-flag (API[512]/[513]) APIs — plausibly
     * steering/throttle/brake/lean, individual roles not distinguished.
     * Ground-truthed via FUN_8c029490. No bike/vehicle system exists on
     * this port, so pop the 6 values to keep the stack balanced
     * (previous stub popped nothing — same bug class as API[397] etc.). */
    asb_pop_ref(s);
    asb_pop_int(s);
    asb_pop_float(s); asb_pop_float(s); asb_pop_float(s);
    asb_pop_int(s);
}

static void api_517(asb_script_t *s)   /* [517] FUN_8c029508  bike_control_2 */
{
    /* DC: pops 4 floats, forwards them to FUN_8c0ca008 (same bike
     * vehicle control cluster as API[516] above). Ground-truthed via
     * FUN_8c029508. Pop the 4 values (previous stub popped nothing —
     * same bug class as API[397] etc.). */
    asb_pop_float(s); asb_pop_float(s); asb_pop_float(s); asb_pop_float(s);
}

static void api_518(asb_script_t *s)   /* [518] FUN_8c029564  bike_control_get */
{
    /* DC: pops 2 ints, forwards them to FUN_8c0c9f6c (same bike vehicle
     * control cluster as API[516] above; the one getter of the four).
     * Ground-truthed via FUN_8c029564. Pop the 2 values and push a 0
     * sentinel (previous stub did neither — same bug class as
     * API[397] etc.). */
    asb_pop_int(s);
    asb_pop_int(s);
    asb_push_int(s, 0);
}

static void api_519(asb_script_t *s)   /* [519] FUN_8c0295a0  bike_control_3 */
{
    /* DC: pops 3 floats, forwards them (after a transform-refresh
     * utility call) to FUN_8c0ca208 (same bike vehicle control cluster
     * as API[516] above). Ground-truthed via FUN_8c0295a0. Pop the 3
     * values (previous stub popped nothing — same bug class as
     * API[397] etc.). */
    asb_pop_float(s); asb_pop_float(s); asb_pop_float(s);
}

static void api_520(asb_script_t *s)   /* [520] FUN_8c0295ec  set_extra_update_gate(flag) (tentative) */
{
    /* DC: pops 1 int, forwards to FUN_8c052d1a — now traced: a trivial
     * store into a single global (`DAT_8c14adc0`). Its only other
     * reference in the corpus (`FUN_8c04d830`, an update/tick-shaped
     * function calling several other subsystems each frame) reads it
     * as a simple gate: `if (DAT_8c14adc0 != 0) FUN_8c03ae0a();` — an
     * extra per-frame call conditionally enabled by this flag,
     * `FUN_8c03ae0a` itself not traced this pass. Ground-truthed via
     * FUN_8c0295ec/FUN_8c052d1a/FUN_8c04d830. No such gate exists on
     * this port, so pop the value (previous stub already did this
     * correctly — label-only fix). */
    asb_pop_int(s);
}

static void api_521(asb_script_t *s)   /* [521] FUN_8c029608  camera_fov_set */
{
    /* DC: pops 1 float, forwards it to FUN_8c112676(value, &camera+0xa0),
     * an FOV-interpolation step (reads/writes cam+0xa0/+0xa4 with a
     * doubling/clamp pattern — looks like a smoothed "animate toward
     * target FOV" helper, distinct from API[211]/set_cam_fov's direct
     * set). No push. Ground-truthed via FUN_8c029608. Fixed a real
     * stack-imbalance bug: the previous stub popped nothing and pushed
     * an ungrounded 0 — backwards on both counts. Not behaviorally
     * implemented (this port's camera doesn't have the two-field
     * current/target smoothing state FUN_8c112676 operates on beyond
     * what API[211] already models via Camera.target_fov). */
    asb_pop_float(s);
}

static void api_522(asb_script_t *s)   /* [522] quit_game — FUN_8c02963c -> FUN_8c04cd80 */
{
    /* DC: takes no VM operand — forwards the calling script's own pointer
     * into FUN_8c04cd80, which runs a handful of internal cleanup calls
     * and then FUN_8c0ce0a4 — a genuine **hardware shutdown routine**:
     * calls the real Dreamcast SDK functions
     * `r11_libshinobi_a__pdExitPeripheral()` (shuts down the controller/
     * peripheral bus) and `r10_libshinobi_a__syHwFinish()` (halts the
     * hardware subsystems), then manipulates SH4 CPU status-register bits
     * directly (MD/RB/BL/FD/IMASK) — the classic "soft-reset back to the
     * Dreamcast BIOS" sequence. Unambiguous: this is the **quit-game /
     * return-to-BIOS call**. No return value. Ground-truthed via
     * FUN_8c02963c -> FUN_8c04cd80 -> FUN_8c0ce0a4 (todo.md's "Block 2
     * deep pass, batch 26" find, resolved further this session). No
     * hardware to shut down on this port, so this stays a no-op (a real
     * implementation would call e.g. `exit()`/`SDL_Quit()` instead).
     * Correct empty shape already. */
    (void)s;
}

static void api_523(asb_script_t *s)   /* [523] FUN_8c0296f4  init_active_object_list */
{
    /* DC: pops 1 int (capacity), forwards it to
     * FUN_8c0a1060(&DAT_8c2d3030, capacity) — the (re)initializer/
     * allocator for the active-object list already used by the batch-24
     * color-flash functions and the batch-26 bike-control sibling
     * cluster (_DAT_8c2d3030/_DAT_8c2d3034 = array pointer + count); a
     * one-time setup call (likely at level load), not a per-object add.
     * Ground-truthed via FUN_8c0296f4. That list isn't modeled on this
     * port, so pop the value to keep the stack balanced (previous stub
     * popped nothing — same bug class as API[397] etc.). */
    asb_pop_int(s);
}

static void api_524(asb_script_t *s)   /* [524] FUN_8c029724  show_title_card */
{
    /* DC: pops (ref, int, int); hides the player (confirmed player-
     * object handle _DAT_8c2e1a38+3 = 0) and renders text via the
     * big-font renderer (s_font_big_8c1330ac) — half of a level-title/
     * chapter-card display pair with API[525] below (hide player, show
     * big title card, then bring the player back). Ground-truthed via
     * FUN_8c029724 (todo.md's "Block 2 deep pass, batch 26" find). No
     * title-card presentation layer exists on this port, so pop the 3
     * values to keep the stack balanced (previous stub popped nothing —
     * same bug class as API[397] etc.). */
    asb_pop_ref(s);
    asb_pop_int(s);
    asb_pop_int(s);
}

static void api_525(asb_script_t *s)   /* [525] FUN_8c029798  hide_title_card */
{
    /* DC: pops 1 int; shows a message via a different renderer then
     * restores the player (_DAT_8c2e1a38+3 = 1) — the closing half of
     * the API[524] title-card pair above. Ground-truthed via
     * FUN_8c029798. Pop the value (previous stub popped nothing — same
     * bug class as API[397] etc.). */
    asb_pop_int(s);
}

static void api_526(asb_script_t *s)   /* [526] FUN_8c0297f8  get_object_field0(ptr) -> value (tentative) */
{
    /* DC: pops 1 int (a pointer), forwards to FUN_8c04bf12 — now
     * traced: a trivial 1-line generic getter, `return *param_1;` —
     * dereferences and returns the pointer's first 4-byte field, no
     * further context available from the callee alone (type of the
     * pointed-to struct not identified). Ground-truthed via
     * FUN_8c0297f8/FUN_8c04bf12. No such generic accessor is modeled
     * on this port, so pop the value and push a 0 sentinel (previous
     * stub already did this correctly — label-only fix). */
    asb_pop_int(s);
    asb_push_int(s, 0);
}

static void api_527(asb_script_t *s)   /* [527] FUN_8c02982c  get_handle_field_0x4 (tentative) */
{
    /* DC: pops 1 int (a resolved handle) and pushes
     * `*(float*)(handle+4)` verbatim via FUN_8c04befc -- a trivial
     * one-line getter, deliberately generic-named since no struct
     * constructor for this handle type was found anywhere in the
     * decompiled corpus (only this API and its sibling API[528] below
     * reference the underlying function at all) -- consistent with
     * this codebase's established pattern of reusing small early
     * struct offsets across different "kinds" of handle (see API[176]/
     * get_object_field_0x1c above for the same caution). **139 real
     * corpus call sites across 139 different scripts** -- a striking
     * 1:1 ratio, suggesting most scripts that use this call it exactly
     * once, consistent with a one-shot query rather than a per-frame
     * poll. Ground-truthed via FUN_8c02982c/FUN_8c04befc. No such
     * handle-field system exists on this port, so pop the value and
     * push a placeholder float (previous stub already did this
     * correctly -- label-only fix). */
    asb_pop_int(s);
    asb_push_float(s, 0.0f);
}

static void api_528(asb_script_t *s)   /* [528] FUN_8c029860  get_handle_field_0x8 (tentative) */
{
    /* DC: pops 1 int (a resolved handle) and pushes
     * `*(int*)(handle+8)` verbatim via FUN_8c04bee8 -- the int-typed
     * sibling getter immediately adjacent to API[527] above, on the
     * exact same handle type (`handle+4`=float, `handle+8`=int; no
     * constructor found for this handle in the decompiled corpus
     * either, same caution about generic-offset reuse applies).
     * Ground-truthed via FUN_8c029860. No such handle-field system
     * exists on this port, so pop the value and push a `0` placeholder
     * (previous stub already did this correctly -- label-only fix). */
    asb_pop_int(s);
    asb_push_int(s, 0);
}

static void api_529(asb_script_t *s)   /* [529] FUN_8c029894  vrmenu_dispatch */
{
    /* DC: pops 2 ints, forwards them to FUN_8c118d54 — the confirmed
     * 6-page VRMenu dispatcher (param_1 = page index 0-5, hard-errors
     * "Invalid VRMenu command" otherwise; page 1 = the Options-menu
     * initializer). This is the game's top-level pause/menu system.
     * Ground-truthed via FUN_8c029894 (todo.md's "Block 2 deep pass,
     * batch 5" find). No pause-menu UI exists on this port, so pop the
     * 2 values to keep the stack balanced (previous stub popped
     * nothing — same bug class as API[397] etc.). */
    asb_pop_int(s);
    asb_pop_int(s);
}

static void api_530(asb_script_t *s)   /* [530] FUN_8c0298c4  init_vrmenu_window_glow */
{
    /* Completing a trace left "untraced": FUN_8c11e1d0 creates one UI
     * widget (the confirmed generic widget-creation call FUN_8c09934a)
     * named "VRMenu_WndMenu_Glow01" -- a window-glow visual effect for
     * the VRMenu system (address-adjacent to the VRMenu dispatcher,
     * API[529]). Ground-truthed via FUN_8c0298c4/FUN_8c11e1d0. Takes no
     * VM operand, forwards the calling script's own pointer. No
     * menu/HUD widget system exists on this port, so this stays a
     * no-op (already had the correct empty shape). */
    (void)s;
}

static void api_531(asb_script_t *s)   /* [531] FUN_8c0298d8  detonate_mine_by_handle */
{
    /* RENAMED AND IMPLEMENTED 2026-08-20 (todo.md (280)).  This was the
     * only one of the 619 with no comment at all -- `{ asb_pop_int(s); }`
     * under the bare label "flag_set", which came from the table position
     * and nothing else.  It sets no flag.
     *
     * FUN_8c0298d8 forwards the popped handle to FUN_8c09d640, which
     * scans a five-entry table (stride 0x18, base 0x8c24d47c) for the
     * slot whose +0x10 object equals it and calls FUN_8c09d6b0 on it.
     * The initialiser names the subsystem: FUN_8c09ce9e resolves
     * "WeaponFX\" + "Mine" and "WeaponFX\" + "Grenade_Explosion" (the
     * first shows as DAT_8c13c348 in the decompile; the rodata there is
     * the string "Mine"), spawns one of each per slot, hides both, and
     * binds every mine to the named light "Sunlight" via FUN_8c0c69dc --
     * the same call API[24] one page up makes.
     *
     * The detonation itself (FUN_8c09d6b0): ASB event 0x1f at the mine's
     * own linked script, state 3, hide the mine, show the explosion and
     * move it onto the mine's transform.
     *
     * 45 real corpus call sites across 45 different scripts, a 1:1 ratio
     * -- one per script that can lay a mine, which matches DSO_MINE.ASB
     * being one of the three prop scripts in every level archive.
     *
     * Implemented in src/mine_pool.c, which carries the full cluster
     * writeup including the one part deliberately left out: the
     * proximity trigger in FUN_8c09d2e8 that decides when a laid mine
     * goes off by itself. */
    mine_pool_detonate_by_handle(asb_pop_int(s));
}

static void api_532(asb_script_t *s)   /* [532] FUN_8c029900  deactivate_grenade_by_handle (tentative) */
{
    /* DC: pops 1 int (a handle) and forwards to FUN_8c077572 --
     * confirmed operating on the exact 6-slot grenade pool
     * (`DAT_8c24019c`, `0x30`-byte stride) this project's grenade-
     * ballistics investigation already ground-truthed (`todo.md`'s
     * "Object <-> object" row). Scans all 6 slots for one whose own
     * handle field matches the popped value and, if found, calls
     * **`FUN_8c0775dc`** on it -- which fires **ASB event `0x1f`**
     * at the grenade's own linked script (the exact `FUN_8c0dc278`
     * event-dispatch call this project has confirmed elsewhere) and
     * resets/reconfigures several per-slot fields (frame-count reset
     * fps-adjusted via the confirmed cutscene-relax flag,
     * `DAT_8c149f5c`; a status byte set; a position/scale write). Reads
     * as "notify this grenade's script of some event and reset/
     * deactivate its slot" -- plausibly the real explosion/despawn
     * trigger, complementing the confirmed spawn/hand-off chain
     * (`FUN_8c07734c`→`API[30]`). 45 real corpus call sites across 45
     * different scripts (1:1). Ground-truthed via FUN_8c029900/
     * FUN_8c077572/FUN_8c0775dc. No such grenade-pool system exists on
     * this port, so pop shape was already correct (label-only fix). */
    asb_pop_int(s);
}

static void api_533(asb_script_t *s)   /* [533] FUN_8c02991c  bool_notify */
{
    asb_pop_int(s);
}

static void api_534(asb_script_t *s)   /* [534] FUN_8c02994c  get_global_8c147b40 (tentative) */
{
    /* DC: takes no VM operand — pushes a global (DAT_8c147b40) directly,
     * a plain getter (global not otherwise identified). Ground-truthed
     * via FUN_8c02994c. That global isn't modeled on this port, so push
     * a 0 sentinel (previous stub pushed nothing — same bug class as
     * API[397] etc.). */
    asb_push_int(s, 0);
}

static void api_535(asb_script_t *s)   /* [535] FUN_8c029964  recalibrate_weapon_timing_for_timescale (tentative, corrected) */
{
    /* DC: takes no VM operand — forwards the calling script's own
     * pointer into FUN_8c016cec, now fully traced (previous pass only
     * confirmed "net_op" was a mislabel without deriving a real name).
     * Picks between 2 candidate frame-rate/timescale constants
     * (`DAT_8c016d2c`/`_DAT_8c016d34`) gated on `DAT_8c149f5c` — the
     * confirmed "cutscene playing" flag documented elsewhere in this
     * file — then recomputes the master timescale-ratio global
     * `DAT_8c147b38` (cited project-wide by many other findings as a
     * shared frame-rate scale factor, e.g. `API[186]`'s `detect_radius`
     * scaling, `FUN_8c030994`'s Counter30 score computation) as
     * `new_const / old_const`, plus its reciprocal `_DAT_8c147b3c`.
     * Then rescales a 4-slot, `0x20`-byte-stride table at
     * `&DAT_8c1523cc` (4 int sub-fields per slot) by dividing every
     * stored value by the freshly-recomputed ratio. **That exact table
     * is indexed by weapon-type** in the confirmed weapon lock-on/fire
     * function (`FUN_8c10ee2c`, `project_weapon_use` writeup) —
     * `&DAT_8c1523cc + weapon_type*0x20`, compared against a per-weapon
     * cooldown-remaining field — so this table holds **per-weapon-type
     * fire-rate/cooldown durations in frame-count units**. Reads as:
     * "the game just switched its internal timescale (entering/exiting
     * a cutscene, which likely runs at a different fixed frame rate),
     * so convert every stored per-weapon cooldown duration from the old
     * frame-count basis to the new one, keeping real-world cooldown
     * time consistent." Ground-truthed via FUN_8c029964/FUN_8c016cec/
     * FUN_8c10ee2c. No such timescale-recalibration system exists on
     * this port (weapon cooldowns aren't frame-rate-relative here), so
     * this stays a no-op. Fixed a real over-pop bug: the previous stub
     * popped 2 refs the real function never consumes — dangerous, same
     * class as the API[560]/[446]/[476] over-pop fixes above. */
    (void)s;
}

static void api_536(asb_script_t *s)   /* [536] show_vrmenu_message(mode, arg2, arg3) (tentative) — FUN_8c029984 -> FUN_8c092f88 */
{
    /* DC: pops 3 ints (mode, arg2, arg3), forwards them to FUN_8c092f88,
     * a 7-way mode dispatcher (0-6) that funnels into a small family of
     * sibling functions: mode 1 (font_Estile-based, `FUN_8c09403c`) and
     * mode 3 (`FUN_8c0941d4`, resolving `"Font_Options_small"`/
     * `"font_message"`/`"font_terminator"` string resources) read as
     * generic message/text display; mode 4 (`FUN_8c0942e4`) resolves
     * `"VR_Green"`/`"VR_Red"`/`"VR_Yellow"` — a traffic-light-style status
     * icon (success/fail/caution). This is very likely part of the
     * already-documented **VRMenu** pause/notification system
     * (`FUN_8c118d54`'s 6-page dispatcher, todo.md batch 5) rather than a
     * new subsystem, though the exact relationship between the two
     * dispatchers isn't confirmed. No return value. Ground-truthed via
     * FUN_8c029984 -> FUN_8c092f88 -> FUN_8c0941d4/FUN_8c0942e4/
     * FUN_8c09403c.
     *
     * Now also the confirmed source of **script event 0x19**: modes 0/1/3
     * drive the engine's generic menu widget (`FUN_8c11d350` create,
     * `FUN_8c11d458` add item, `FUN_8c11d62c` show, `FUN_8c11dca0` tick),
     * whose tick fires 0x19 to *every* registered script when the player
     * commits a choice — arg0 = item index, arg1 = that item's chosen
     * option (or, on the cancel button, the last item's last option).
     * The corpus has zero handlers for 0x19: the shipped dialogs read the
     * answer through the widget's C callback (`menu+0x64`) instead. All
     * 111 API[536] sites are LICENCE_* scripts, so in practice this is
     * the bike-licence test's retry prompt. See todo.md (176).
     *
     * No VRMenu system exists on this port, so this stays
     * a no-op. Pop the 3 values (previous stub popped nothing — same bug
     * class as API[397] etc.). */
    asb_pop_int(s);
    asb_pop_int(s);
    asb_pop_int(s);
}

static void api_537(asb_script_t *s)   /* [537] FUN_8c0299c0  init_ramirez_spiders */
{
    /* DC: takes no VM operand — forwards the calling script's own
     * pointer into FUN_8c0b5380, which loads Spider/Spider_Coll/
     * Spider_Interface resources under Ramirez_Spiders_ and spawns a
     * fixed pool of exactly 4 spiders (2 sub-objects each: visual model
     * + collision proxy), following a named patrol path (Spiders_Path) —
     * the "Ramirez's Spiders" mini-boss encounter's pool initializer,
     * distinct from API[538]'s later per-spawn call (see the "batch 27"
     * finding below). Ground-truthed via FUN_8c0299c0 (todo.md's "Block
     * 2 deep pass, batch 3" find). No mini-boss/spider subsystem exists
     * on this port, so there's nothing to spawn — correct empty shape
     * already. */
    (void)s;
}

static void api_538(asb_script_t *s)   /* [538] FUN_8c0299d8  spawn_spider */
{
    /* DC: pops 3 floats (vec3 position), forwards them to FUN_8c0b630e
     * — spawns a "Ramirez's Spiders" mini-boss instance: claims an
     * empty slot in the fixed 4-slot pool, sets position + HP-like
     * fields, resolves model/animation, marks both sub-objects (visual
     * + collision proxy) visible, registers a job (same registry as
     * API[413]), and dispatches the spider's script with event 0x1e,
     * value 0. Ground-truthed via FUN_8c0299d8 (todo.md's "Block 2 deep
     * pass, batch 27" find — the complete spider mini-boss encounter
     * API surface). No mini-boss subsystem exists on this port, so pop
     * the 3 values to keep the stack balanced (previous stub popped
     * nothing — same bug class as API[397] etc.). */
    asb_pop_float(s);
    asb_pop_float(s);
    asb_pop_float(s);
}

static void api_539(asb_script_t *s)   /* [539] FUN_8c029a14  reset_spider */
{
    /* DC: pops 1 int (spider handle), forwards it to FUN_8c0b64cc —
     * finds the spider by handle and resets/retreats it to idle
     * (difficulty-scaled timer field + animation-state reset). Ground-
     * truthed via FUN_8c029a14. Pop the value (previous stub popped
     * nothing — same bug class as API[397] etc.). */
    asb_pop_int(s);
}

static void api_540(asb_script_t *s)   /* [540] FUN_8c029a3c  enable_spiders */
{
    /* DC: pops 1 int; param==0 hides all 8 spider sub-objects (4 slots
     * x 2 each) and clears the tracked-slot/active-count globals — the
     * whole-encounter enable/disable toggle. Ground-truthed via
     * FUN_8c029a3c. Pop the value (previous stub popped nothing — same
     * bug class as API[397] etc.). */
    asb_pop_int(s);
}

static void api_541(asb_script_t *s)   /* [541] FUN_8c029a64  engage_spider */
{
    /* DC: pops 1 int (spider handle), forwards it to FUN_8c0b6876 —
     * marks the slot as the tracked one and switches to modal mode
     * 0x1d (a 7th confirmed "special mode"), reads as triggering the
     * boss-fight camera/combat mode when the player engages a spider.
     * Ground-truthed via FUN_8c029a64.
     *
     * PARTLY IMPLEMENTED 2026-08-19 (todo.md (258)).  The mode switch is
     * literal in FUN_8c0b6876 -- `FUN_8c073870(0x1d)` -- and the port has
     * had the mode register since API[223]/[224] were wired, so that half
     * costs one line.  Mode 29 sits in the same engine-only 26..30 band
     * as API[436]'s mode 28.
     *
     * The rest of FUN_8c0b6876 is not reproduced: it also patches two
     * function pointers (PTR_FUN_8c0b6994 <- FUN_8c037520, the camera
     * activator) and marks the tracked spider slot, neither of which this
     * port models. */
    int handle = asb_pop_int(s);
    game_mode_set(0x1d);
    fprintf(stderr, "[asb] engage_spider: handle=%d, mode -> 29\n", handle);
}

static void api_542(asb_script_t *s)   /* [542] FUN_8c029a8c  kill_spider */
{
    /* DC: pops 1 int (spider handle), forwards it to FUN_8c0b69a4 —
     * damages/kills the spider; if it was the tracked one, switches to
     * mode 5 and fires script event 0x1e with value 10 (vs. 0 at
     * spawn), clearing the tracked slot — the "last spider defeated ->
     * boss-defeat sequence" trigger. Ground-truthed via FUN_8c029a8c.
     * Pop the value (previous stub popped nothing — same bug class as
     * API[397] etc.). */
    asb_pop_int(s);
}

static void api_543(asb_script_t *s)   /* [543] reset_spider_encounter -- was mislabeled generic "enemy_op" */
{
    /* NOT a generic enemy op -- ground-truthed via FUN_8c0b6a40's full
     * body: loops the confirmed 4-slot, 0x3c-stride "Ramirez's Spiders"
     * mini-boss array (`DAT_8c25c108`/`DAT_8c25c140`, the same table
     * `spawn_spider`/`reset_spider`/`enable_spiders`/`engage_spider`/
     * `kill_spider` (API[538]-[542]) operate on) and for each spider:
     * fires script event `0x1e` with value `2` (a *third* distinct value
     * alongside spawn's `0`/API[538] and kill's `10`/API[542] — reading
     * as "encounter reset/aborted", not spawned or killed), clears its
     * active flag, hides both its sub-objects (via the confirmed
     * visibility-toggle byte at `+3` plus a second byte at `+0x1ea`),
     * then clears the whole-encounter tracked-slot global `_DAT_8c25c1fc`
     * and an active-count global `DAT_8c151bf0`. Reads as **"fully tear
     * down/reset the spider mini-boss encounter"** -- broader than
     * API[540]/`enable_spiders(0)`'s pure hide-toggle (this also resets
     * per-spider AI/script state via the event fire), likely used when
     * the encounter is aborted or the player leaves its trigger area.
     * Takes no VM operand, forwards the calling script's own pointer,
     * confirmed zero pop/push-helper calls anywhere in its body.
     * Ground-truthed via FUN_8c029aaa -> FUN_8c0b6a40 -> FUN_8c0dc278.
     * Fixed a real over-pop bug: the previous stub popped 1 int the real
     * function never consumes — same class as the
     * API[560]/[446]/[476]/[535] over-pop fixes above. No spider
     * encounter exists on this port, so this stays a no-op. */
    (void)s;
}

static void api_544(asb_script_t *s)   /* [544] FUN_8c029acc  is_spider_part */
{
    /* DC: pops 1 int (object handle), forwards it to FUN_8c0b6adc —
     * a membership-test getter: "is this handle one of the spider's two
     * sub-objects?", pushes the bool result. Ground-truthed via
     * FUN_8c029acc. Pop the value and push a 0 sentinel (previous stub
     * did neither — same bug class as API[397] etc.). */
    asb_pop_int(s);
    asb_push_int(s, 0);
}

static void api_545(asb_script_t *s)   /* [545] FUN_8c029af2  reset_DAT_8c151d78 -- was mislabeled "ai_patrol_op" */
{
    /* Real body (FUN_8c0d1410) is a one-line global reset:
     * DAT_8c151d78 = 0. Ground-truthed earlier this session while tracing
     * the generic engine-state context push/pop mechanism (API[096]/[097],
     * FUN_8c09baec/FUN_8c09bbfc): DAT_8c151d78 is just one of ~18 fields
     * saved/restored by that snapshot pair, with no patrol-AI-specific
     * meaning found -- the "ai_patrol_op" label was an unverified guess
     * from an earlier, less rigorous pass. Corrected; still a no-op stub
     * since this port doesn't model that context-snapshot mechanism (see
     * API[096]/[097]'s own comments). */
    (void)s;
}

static void api_546(asb_script_t *s)   /* [546] register_named_record(ref, id, f1, f2, extra) (tentative) — FUN_8c029b18 -> FUN_8c0d1d18 */
{
    /* DC: pops ref, int, float, float, int (5 total, in that call
     * order), forwards them to FUN_8c0d1d18, which appends a new 0x54-
     * byte record to a growing staging table (index = the monotonic
     * counter `DAT_8c151d78`, incremented after write) and forwards the
     * last field through the still-untraced `FUN_8c1247d4`. `API[547]`/
     * `[548]` below are this table's lookup/commit counterparts: the
     * *live*, searchable copy of this table (base `-0x73d68980`) is what
     * the confirmed lookup helper `FUN_8c0d14d4` scans by ID — this
     * staging table only becomes searchable once `API[548]`/
     * `commit_named_records` copies it over. Sits in the enemy-AI-
     * adjacent API range (neighbouring the `ai_patrol_op`/`ai_alert_op`
     * stubs), so plausibly an AI waypoint/marker/cue registry — not
     * confirmed by any string, hence tentative. No return value.
     * Ground-truthed via FUN_8c029b18 -> FUN_8c0d1d18 (todo.md's "Block 2
     * deep pass, batch 27" find). Pop the correct shape (previous stub
     * popped nothing — same bug class as API[397] etc.). */
    asb_pop_ref(s);
    asb_pop_int(s);
    asb_pop_float(s);
    asb_pop_float(s);
    asb_pop_int(s);
}

static void api_547(asb_script_t *s)   /* [547] lookup_named_record(id, out1, out2, out3) -> bool (tentative) — FUN_8c029b78 -> FUN_8c0d1adc */
{
    /* DC: pops 4 ints (id + 3 out-pointers), forwards them to
     * FUN_8c0d1adc, which calls the confirmed lookup helper
     * `FUN_8c0d14d4(id)` against the *live* copy of `API[546]`'s table
     * and, if found, writes the record's 3 non-id fields through the 3
     * out-pointers, returning `1`; else returns `0` without touching
     * them. No return value modeled on this port (the DC's own return
     * value is discarded by its caller per the decompile — an
     * `undefined4` result never assigned anywhere). Ground-truthed via
     * FUN_8c029b78 -> FUN_8c0d1adc -> FUN_8c0d14d4. Pop the 4 values
     * (previous stub popped nothing — same bug class as API[397] etc.). */
    asb_pop_int(s);
    asb_pop_int(s);
    asb_pop_int(s);
    asb_pop_int(s);
}

static void api_548(asb_script_t *s)   /* [548] commit_named_records (tentative) — FUN_8c029bbc -> FUN_8c0d141a */
{
    /* DC: takes no VM operand — forwards the calling script's own pointer
     * into FUN_8c0d141a, which copies every staged record (0-
     * `DAT_8c151d78`) from the staging table `API[546]` appends to,
     * into the live table `API[547]`'s lookup scans — making the batch
     * of newly-registered records searchable — then invalidates a
     * companion index-cache array (`0x8c296280`, set to `-1` per staged
     * entry). Reads as a **"finalize/publish this batch of registered
     * records"** call. Ground-truthed via FUN_8c029bbc -> FUN_8c0d141a.
     * Correct empty shape already. */
    (void)s;
}

static void api_549(asb_script_t *s)   /* [549] FUN_8c029bd0  ai_alert_op */
{
    (void)s;
}

static void api_550(asb_script_t *s)   /* [550] sync_named_records (tentative) — FUN_8c029bec -> FUN_8c0d17f2 */
{
    /* DC: takes no VM operand — forwards the calling script's own pointer
     * into FUN_8c0d17f2, a **major find**: this is a delta/diff encoder
     * for the exact same named-record table `API[546]`-`[548]` register/
     * lookup/commit (`DAT_8c151d78` count, `0x54` stride). It compares
     * each *live* record (`-0x73d68980` base) against a *previous-
     * snapshot* copy of the same fields (`-0x73d5397x` base — the exact
     * offsets `API[546]`/`FUN_8c0d1d18`'s staging table writes to),
     * builds a per-field-changed bitmask (id/field2/field3), and for any
     * record that changed, encodes a compact update into an output
     * buffer via 3 byte/string-encoding helpers (`FUN_8c0d162c`/
     * `FUN_8c0d16c2`/`FUN_8c0d164e`) before marking it "synced"
     * (`-0x73d68930 = 1`). A secondary code path parses a small command
     * stream (via `FUN_8c0d1520`/`FUN_8c0d15b6`/`FUN_8c0d1542`) to
     * targeted-update a single named record instead of a full scan. This
     * diff/delta-encode-changed-records-into-a-buffer shape strongly
     * suggests the named-record registry is a **network state-
     * synchronization / replication system**, not a purely local AI
     * marker table as originally guessed for `API[546]`-`[548]` — plausibly
     * tied to Headhunter's Dreamcast online co-op mode (broadband
     * adapter support), syncing per-entity AI/world state between
     * clients. Not confirmed by any string. No such system exists on
     * this port, so this stays a no-op. Ground-truthed via FUN_8c029bec
     * -> FUN_8c0d17f2 (todo.md's "Block 2 deep pass, batch 28" find,
     * resolved further this session). Correct empty shape already. */
    (void)s;
}

static void api_551(asb_script_t *s)   /* [551] set_named_record_field(id, value) (tentative) — FUN_8c029c04 -> FUN_8c0d1be4 */
{
    /* DC: pops 2 ints (value, id), forwards them to FUN_8c0d1be4, which
     * calls the confirmed lookup `FUN_8c0d14d4(id)` against the *live*
     * named-record table (`API[546]`-`[548]`/`[550]`'s registry, the
     * one `sync_named_records` diffs for likely network replication)
     * and, if found, writes `value` into a 4th, parallel per-record
     * array (`-0x73d69d80` base, distinct from the 3 fields
     * `register_named_record` already writes) — a field this port's
     * cluster naming hadn't captured yet. No return value.
     * Ground-truthed via FUN_8c029c04 -> FUN_8c0d1be4 -> FUN_8c0d14d4.
     * Pop the 2 values (previous stub popped nothing — same bug class
     * as API[397] etc.). */
    asb_pop_int(s);
    asb_pop_int(s);
}

static void api_552(asb_script_t *s)   /* [552] FUN_8c029c34  set_goggles_visible */
{
    int32_t on = asb_pop_int(s);
    int ps = asb_get_player_slot();
    GameObject *player = (ps >= 0) ? objman_get(objman_get_global(), ps) : NULL;
    if (player && player->aob_model) {
        aob_set_surface_visible_by_name(player->aob_model, "Goggles", on != 0);
        aob_set_surface_visible_by_name(player->aob_model, "Goggles_Head", on != 0);
        aob_set_surface_visible_by_name(player->aob_model, "All_Head", on == 0);
    }
}

static void api_553(asb_script_t *s)   /* [553] init_searchlight(fx_name, lightmap_name) — FUN_8c029d60 -> FUN_8c0e4208 
     *
     * SHARPENED 2026-08-14 (todo.md (215)): the scripts name this
     * outright. All 4 corpus call sites pass one of two string PAIRS --
     * ("ScanCam", "ScanCam_Lightmap_02") and ("Searchlight",
     * "Lightmap_Search") -- in LICENCE_A04, SXX_LAB_CORRIDOR,
     * SXX_SHIP_DECK_WATER and SXX_SHIP_MAIN_F3. The first argument is
     * resolved under the fixed prefix at 0x8c13f9f4, which is "FX\\";
     * the second, previously called "extra_ref", goes to FUN_8c095930 --
     * the SAME load_lightmap API[238] forwards to -- and its returned
     * slot index is cached in _DAT_8c2d39e4 for the rest of the level.
     * So this is a searchlight / scanning-camera system, and API[555]/
     * API[556]'s "bone-aim direction" is its BEAM aiming. Per frame,
     * FUN_8c0e4ac6 raycasts the beam against the world .ACT layer
     * (FUN_8c0470da(DAT_8c148ce0, ...)), registers a projected lightmap
     * into the 10-slot glow pool at 0x8c2483ac (intensity 70.8, lifetime
     * 3 frames, re-armed every frame -> a continuous beam), and on
     * catching the player fires ASB event 0x1e -- the confirmed scripted
     * alarm. That makes the searchlight a non-scripted producer of 0x1e,
     * alongside API[178]/[185]/[190].
     */
{
    /* DC: pops 2 refs, forwards them to FUN_8c0e4208, which resolves
     * type_name_ref to a type index under directory `&DAT_8c13f9f4` and
     * stores it in `_DAT_8c2d39b0` — the exact fixed type-index global
     * API[554]/spawn_typed_prop (this table's very next entry) reads when
     * spawning. Also resets the prop live-count (`DAT_8c151e3c = 0`) and
     * zeroes a 0x30-byte buffer right after it, then resolves extra_ref
     * via a second, untraced resolver (`FUN_8c095930`) into
     * `_DAT_8c2d39e4`. Reads as the **init/setup call for the generic
     * typed-prop/decoration spawner system**, run once before any
     * `spawn_typed_prop` calls. No return value. Ground-truthed via
     * FUN_8c029d60 -> FUN_8c0e4208 (todo.md's "Block 2 deep pass, batch
     * 28" find, connected to API[554] this session). Pop the 2 refs
     * (previous stub popped nothing — same bug class as API[397] etc.). */
    asb_pop_ref(s);
    asb_pop_ref(s);
}

static void api_554(asb_script_t *s)   /* [554] FUN_8c029d90  spawn_searchlight(size, x, y, z, mode) -> slot */
{
    /* CORRECTION 2026-08-15 (todo.md (235)): this was labelled
     * "spawn_typed_prop" and called "a generic typed-prop/decoration
     * spawner". It is not generic — it is the allocator of the
     * SEARCHLIGHT/ScanCam module (API[553] init_searchlight,
     * API[555] set target, API[556] update direction, per-frame
     * consumer FUN_8c0e4ac6). Its fixed type index _DAT_8c2d39b0 is the
     * one API[553] resolves from "FX\<name>", i.e. "Searchlight" or
     * "ScanCam". All 10 corpus call sites live in exactly the 4 scripts
     * that also call API[553]: LICENCE_A04, SXX_LAB_CORRIDOR (6),
     * SXX_SHIP_DECK_WATER (2), SXX_SHIP_MAIN_F3.
     *
     * Real ROM signature: FUN_8c0e4264(int r4, vec3 *r5, float fr4).
     * Pop order here is (size_f, z, y, x, mode_i) — pop1 is the float
     * that lands at slot+0x64 and drives the projected light radius
     * ((slot+0x64)^2 * 1150.0, see todo.md (214)): 0.6 in three levels
     * (radius 414), 1.5 in SXX_LAB_CORRIDOR (radius 2587). The vec3 is
     * byte-identical (3534, 915, -2848) at ALL TEN call sites, so it is
     * a placeholder seed for slot+0x38, overwritten by API[555] with the
     * real target object's matrix translation on the very next call.
     *
     * DC: pops 4 floats + 1 int, forwards them to FUN_8c0e4264, which
     * calls the confirmed real spawn function FUN_8c09934a directly
     * with that fixed type index, allocating a slot in its own
     * 0x88-byte-stride table at 0x8c2d3460 (count DAT_8c151e3c) and
     * returning the new slot index. Ground-truthed via FUN_8c029d90. This
     * port has no equivalent typed-prop tracking array, so pop the 5
     * values and push a -1 "no handle" sentinel instead of leaving the
     * stack unbalanced (previous stub did neither — same bug class as
     * API[397] etc.). */
    asb_pop_float(s); asb_pop_float(s); asb_pop_float(s); asb_pop_float(s);
    asb_pop_int(s);
    asb_push_int(s, -1);
}

static void api_555(asb_script_t *s)   /* [555] FUN_8c029df4  set_searchlight_target(slot, object_handle) */
{
    /* RENAMED 2026-08-15 (todo.md (235)): "bone-aim" was the shape-derived
     * placeholder name from todo.md (1010). The module is the
     * SEARCHLIGHT/ScanCam system (API[553] init, API[554] spawn, API[556]
     * update, FUN_8c0e4ac6 per frame). This call aims a searchlight slot
     * at an object: slot+0x44 = the object, slot+0x38 = that object's
     * matrix translation (FUN_8c09aeb2). slot+0x38 is exactly the point
     * FUN_8c0e4ac6 casts its two beam rays through and measures against
     * the player position before raising script event 0x1e. **10** corpus
     * call sites in 4 scripts, not 2 (the "2 real corpus call sites" below
     * came from a report that silently omitted APIs whose arguments are
     * all numeric literals — see todo.md (235)).
     *
     * DC: pops 2 ints, forwards to FUN_8c0e4512 — now traced: writes
     * the value into a slot of a `0x88`-byte-stride table (base
     * `-0x73d2cb5c`) and, if non-null, resolves an attach point via
     * `FUN_8c09aeb2` into an adjacent field of the SAME slot (base
     * `-0x73d2cb68`, `0xc` bytes earlier). **Both of these exact bases
     * are read by `FUN_8c0e4584`/`FUN_8c0e4ac6`** — the confirmed
     * bone-aim-direction system `API[556]`/`update_bone_aim_direction`
     * already documents. This makes `API[555]` the registration/setter
     * half of that same system: "point this bone-aim slot at this
     * object handle", closing a sibling pair with `API[556]`. 2 real
     * corpus call sites. Ground-truthed via FUN_8c029df4/FUN_8c0e4512/
     * FUN_8c0e4584/FUN_8c0e4ac6. No such bone-aim system exists on this
     * port, so pop the 2 values (previous stub already did this
     * correctly — label-only fix). */
    asb_pop_int(s);
    asb_pop_int(s);
}

static void api_556(asb_script_t *s)   /* [556] update_searchlight_direction(slot, obj) — FUN_8c029e24 -> FUN_8c0e4584 */
{
    /* RENAMED 2026-08-15 (todo.md (235)): "bone-aim" was a shape-derived
     * placeholder. This is the searchlight/ScanCam direction solver; its
     * 0x88-stride table is the module-private one at 0x8c2d3460 (five
     * users, all in this module), NOT the shared object-type table
     * _DAT_8c24dab8 (47 users) an older note blamed. It writes slot
     * fields +0x48/+0x54/+0x5c/+0x60 and reads +0x38..+0x40 (the aim
     * point API[555] seeds). 10 corpus call sites in the same 4 scripts
     * as API[553]/[554]/[555]. */
    /* DC: pops 2 ints, forwards them to FUN_8c0e4584 (520 dense lines,
     * heavy SH4 paired-single decompiler noise throughout). Structural
     * evidence: clears two fields (`+0x44`/`+0x40`) of the confirmed
     * `0x88`-byte-stride object-type-slot record (`_DAT_8c24dab8`,
     * same table `API[55]`/`add_object_lod_level` and `FUN_8c0e49b8`
     * — a sibling function sharing this exact record — operate on);
     * reads 3 fields at offsets `+0x14`/`+0x24`/`+0x34` of a second
     * object argument (stride `0x10`, bone/skeleton-shaped, same
     * `+0x1e7`/`+0x1d8` node-lookup pattern seen in `FUN_8c0ca764`);
     * and calls the confirmed trig helpers `FUN_8c124120`/`FUN_8c124260`
     * plus an angle-normalization utility (`FUN_8c0e4450`, wraps a float
     * into a fixed range via repeated add/subtract). Reads as a
     * **procedural bone-aim/facing-direction solver** for an object-type
     * instance — plausibly related to the already-documented "Dynamic
     * Head" head-tracking system (`FUN_8c05d444`, todo.md's batch-1
     * find) but not confirmed as the same mechanism. No return value.
     * Ground-truthed via FUN_8c029e24 -> FUN_8c0e4584 -> FUN_8c0e4450/
     * FUN_8c124120/FUN_8c124260. No such system exists on this port, so
     * pop the 2 values (previous stub popped nothing — same bug class
     * as API[397] etc.). */
    asb_pop_int(s);
    asb_pop_int(s);
}

static void api_557(asb_script_t *s)   /* [557] FUN_8c029e98  set_bone_aim_angle_limits(slot, 5 floats) (tentative) */
{
    /* DC: pops 5 floats + 1 int (6 total — re-counted via this session's
     * automated pop/push audit, tools/pop_push_audit.py; the original
     * implementation undercounted the floats by one), forwards to
     * FUN_8c0e49b8 — a pure math function (no global reads at all,
     * purely parameter/local-driven) that computes a normalized/
     * wrapped angle value (`FUN_8c124120`) from a ratio of 2 of the
     * popped floats, then writes 3 output fields into
     * `iVar1*0x88 + -0x73d2cb48/44/40` — **the EXACT SAME `0x88`-byte-
     * stride table base** this session's own confirmed bone-aim-
     * direction system uses (`API[555]`/`set_bone_aim_target`,
     * `API[556]`/`update_bone_aim_direction`, bases `-0x73d2cb5c`/`68`,
     * this function's targets sit a few fields further into the same
     * struct). Reads as configuring angle-limit/clamp parameters for a
     * bone-aim slot — a 3rd confirmed entry point into that system.
     * Ground-truthed via FUN_8c029e98/FUN_8c0e49b8 (cross-referenced
     * against `API[555]`/`[556]`'s own struct-base addresses). No such
     * bone-aim system exists on this port, so pop the correct shape
     * (previous stub already did this correctly — label-only fix). */
    asb_pop_float(s); asb_pop_float(s); asb_pop_float(s); asb_pop_float(s); asb_pop_float(s);
    asb_pop_int(s);
}

static void api_558(asb_script_t *s)   /* [558] FUN_8c029e54  dispatch_mode_value(mode, value) (tentative, low confidence) */
{
    /* DC: pops (mode, value); mode==0 forwards value to FUN_8c0e441c,
     * else to FUN_8c0e43d8 — a bool-branched dispatch, no return value.
     * Ground-truthed via FUN_8c029e54. Pop the 2 values (previous stub
     * popped nothing — same bug class as API[397] etc.). */
    asb_pop_int(s);
    asb_pop_int(s);
}

static void api_559(asb_script_t *s)   /* [559] FUN_8c029f00  set_subtitle_display_enabled */
{
    /* DC: pops 1 int, forwards it (as a bool) to FUN_8c08ed46, which
     * sets the master flag FUN_8c08e9b2's per-frame subtitle renderer
     * gates on -- the enable/disable counterpart to API[237]'s
     * show_localized_dialogue_line above. Ground-truthed via
     * FUN_8c029f00/FUN_8c08ed46. No subtitle-rendering system exists on
     * this port; pop shape was already correct (no bug to fix). */
    /* 2026-07-25: IMPLEMENTED -- drives ui_text's subtitle gate, the direct
     * equivalent of the DC's master flag. The "No subtitle-rendering system
     * exists on this port" note above is retracted. */
    asb_ensure_ui_text();
    ui_text_set_subtitles_enabled(asb_pop_int(s));
}

static void api_560(asb_script_t *s)   /* [560] FUN_8c029f1e  show_intermission_screen -- was mislabeled "audio_3d_op" */
{
    /* NOT audio-related at all -- finishing the trace a prior session
     * flagged but didn't complete: FUN_8c08e970 resolves a path via
     * FUN_8c0a1914(s_intermission_, s_intermission) (a folder+file pair
     * both literally named "intermission"), passes it into FUN_8c0992fc
     * -- a thin wrapper around the confirmed generic UI widget-creation
     * call FUN_8c09934a (same one used by API[14]/[444]/[476]/[603]) --
     * then calls FUN_8c011498(0,0,1.0f,...) on the result (a fade/alpha
     * set, most likely). This creates/shows the between-level
     * "intermission" loading-transition screen widget. Takes no VM
     * operand, forwards the calling script's own pointer. Zero
     * pop/push-helper calls in either function -- the previous stub's
     * 3-value pop (2 floats + 1 ref) had no basis in the decompile and
     * was already fixed to the correct empty shape (dangerous over-pop
     * class, same as API[328]/[559]'s finding in todo.md). No menu/HUD
     * widget system exists on this port, so this stays a no-op. */
    (void)s;
}

static void api_561(asb_script_t *s)   /* [561] FUN_8c029f40  detect_current_disc (tentative) */
{
    /* DC: takes no VM operand — forwards the calling script's own
     * pointer into FUN_8c09ebc4, the confirmed multi-disc GD-ROM swap
     * detector (formats DISC_disk_%d_id for discs 1/2, records which is
     * present). Ground-truthed via FUN_8c029f40 (todo.md's "Block 2
     * deep pass, batch 6" find). No disc-swap detection is meaningful
     * on this port (single combined asset tree), so correct empty
     * shape already. */
    (void)s;
}

static void api_562(asb_script_t *s)   /* [562] FUN_8c029f54  set_current_language (was mislabeled "set_timer") */
{
    /* DC: DAT_8c152470 = popped_value; — the same global read directly by
     * API[332]/get_current_language. The pre-existing "set_timer" label
     * was an unverified guess; corrected after re-reading this function
     * and finding it writes the confirmed language-select global. */
    int lang = asb_pop_int(s);
    if (lang < 0 || lang > 4) return;
    g_config.language = lang;
}

/* ------------------------------------------------------------------ */
/* Room/zone system (API[563]-[567])                                   */
/* ------------------------------------------------------------------ */
/*
 * Ground truth, traced this session from FUN_8c029f98/FUN_8c06e728
 * (register_room), FUN_8c06e6d4 (room lookup by ID, linear scan matched
 * on room+0x43c), FUN_8c06e844 (reset_room_system: just zeroes the
 * registry count + current-room pointer), FUN_8c02a074/FUN_8c06ecc8
 * (assign_enemy_to_room), and FUN_8c02a0b0/FUN_8c06ef30/FUN_8c06ed68
 * (enter_room + the real room-transition/activation handler):
 *
 *   assign_enemy_to_room(room_id, enemy, start_dormant) appends the enemy
 *   to the room's list and sets a per-enemy marker (DC enemy+0x1317/+0x1318):
 *   start_dormant==0 -> marker=1 ("not managed by the room system, leave
 *   its active state alone"); start_dormant!=0 -> marker=0 ("genuinely
 *   dormant, eligible for room-entry auto-(de)activation" — the classic
 *   ambush pattern: enemy waits inert until the player's room-triggered
 *   into this room). If the room is already current at assign time, the
 *   enemy is activated immediately instead of staying dormant.
 *
 *   enter_room(room_id) (FUN_8c06ef30) is a no-op if room_id already ==
 *   the current room. room_id==-1 is a special early-out that force-sets
 *   "no current room" WITHOUT touching any enemy (matches DC exactly —
 *   FUN_8c06ed68, the real activation function, isn't even called for
 *   -1). Otherwise FUN_8c06ed68 deactivates **every** enemy assigned to
 *   **any** room — no marker test on that side, ROM-verified — then, if the
 *   target room exists and is armed-but-not-cleared, activates only that
 *   room's members that are still in play. An unregistered/zero room_id
 *   behaves like "enter no room" (deactivate-all only).
 *
 *   Not ported: FUN_8c06e728/FUN_8c06ed68 also consult FUN_8c07100c(0xbe/
 *   0xbf,...), a generic numbered-flag store distinct from this port's
 *   existing g_asb_flags/API[272]/[273] bitfield. **Traced 2026-08-12**
 *   (todo.md (177)) — the earlier guess ("room manually disabled" override
 *   plus "room already unlocked" latch) had the polarity of one of them
 *   backwards:
 *     0xbf = "room armed"   — an ENABLE. FUN_8c06ed68 refuses to activate a
 *            room without it; set by enter_room (FUN_8c06ef30) and by
 *            API[572]/FUN_8c06e800, both gated on 0xbe being clear.
 *     0xbe = "room cleared" — set by FUN_8c06f020 and by FUN_8c06f084 at the
 *            moment the room's last member goes out of play (the same moment
 *            it broadcasts event 0x22). Blocks re-arming, blocks activation,
 *            and force-marks any enemy later assigned to that room as spent.
 *   Both banks are persistent (the store the VMU save writes), so room-clear
 *   state survives a save/load. Still not modelled here — see api_566 for why
 *   the cleared latch has no producer on this port. register_room's other 2 popped
 *   values (an int + a float, feeding DC room+0x110/+0x111/+0x112) are
 *   also unmodeled — their exact field roles are ambiguous in the
 *   decompile (FPSCR_SZ-branch-dependent, i.e. Ghidra couldn't resolve
 *   which SH4 FPU precision mode was active), and nothing traced so far
 *   consumes them, so guessing at semantics wasn't worth the risk.
 *
 * On this port "enemy" is an objman slot handle (this file's convention
 * everywhere else via asb_resolve_obj), not a raw DC struct pointer.
 * Activation is implemented by reusing the existing render_mode gate
 * (render_mode==2 already skips update/render everywhere, from the
 * kill/despawn cluster) rather than inventing a new field/consumer.
 */
#define ASB_MAX_ROOMS          64
#define ASB_MAX_ROOM_ENEMIES   64
/* 8 was too small: S22_GS registers 11 trigger points on room 0 and dropped 3
 * of them ("trigger table full"), and the corpus maximum on a single room is
 * 12 (LICENCE_B04, room 28). 16 clears that with margin. Only observable at
 * all since the cell ids became distinct -- before that every trigger matched
 * everywhere, so losing a few made no visible difference. */
#define ASB_MAX_ROOM_TRIGGERS  16

typedef struct {
    int grid_index;
    int cell_id;     /* act_classify_point() result for this trigger point's own position */
    float point[3];  /* the position it was registered at -- kept for the self-test below */
} AsbRoomTrigger;

typedef struct {
    int id;
    int enemy_count;
    int enemy_slot[ASB_MAX_ROOM_ENEMIES];
    int enemy_dormant[ASB_MAX_ROOM_ENEMIES];  /* 0 = eligible for room-entry auto-(de)activation */
    int trigger_count;
    AsbRoomTrigger triggers[ASB_MAX_ROOM_TRIGGERS];
} AsbRoom;

static AsbRoom  g_asb_rooms[ASB_MAX_ROOMS];
static int      g_asb_room_count = 0;
static int      g_asb_room_selftest_done = 0;
/* DC's "current room" (DAT_8c14b40c) is a POINTER, NULL meaning "none" --
 * NOT an ID-based sentinel. This matters: room ID 0 is a real, registered
 * room in the actual game data (confirmed live: S22_GS.ASB's very first
 * register_room call is register_room(0, 1, 3.0)), so a "0 = no room"
 * int sentinel would silently misidentify that room as "no room". Track a
 * pointer here too, mirroring the DC exactly. */
static AsbRoom *g_asb_current_room = NULL;

static AsbRoom *asb_room_find(int id)
{
    for (int i = 0; i < g_asb_room_count; i++)
        if (g_asb_rooms[i].id == id) return &g_asb_rooms[i];
    return NULL;
}

/* NOTE the asymmetry -- it is the ROM's, verified instruction by instruction
 * (2026-08-12, todo.md (177)). FUN_8c06ed68's deactivate loop
 * (0x8c06eda0-0x8c06edce) walks every room's whole member list and stores 0
 * unconditionally; only the activate loop (0x8c06ee46-0x8c06ee72) gates on the
 * per-member "out of play" field, skipping any member whose field is non-zero.
 * This function used to apply the gate in both directions, which kept enemies
 * assigned with start_dormant == 0 alive across a room transition that the DC
 * switches off for good (23 of 212 API[566] sites in 13 scripts). */
static void asb_room_set_enemies_active(AsbRoom *room, int active)
{
    for (int i = 0; i < room->enemy_count; i++) {
        if (active && !room->enemy_dormant[i]) continue;   /* out of play: never re-activated */
        GameObject *obj = asb_resolve_obj(room->enemy_slot[i]);
        if (obj) obj->render_mode = active ? 0 : 2;
    }
}

/* Shared core of enter_room (API[567]) -- factored out so the automatic
 * trigger-point detector below (asb_room_check_triggers) can transition
 * rooms exactly the same way a scripted enter_room() call does. Mirrors
 * FUN_8c06ed68: no-op if target is already current, deactivate every
 * room-assigned enemy everywhere, then activate only the target room's
 * members that are still in play (see asb_room_set_enemies_active).
 * Unlike API[567], this has no -1 special case -- callers pass a real
 * room_id or don't call it at all. */
/* Flag banks 0xbe ("room cleared") and 0xbf ("room armed"), indexed by room id
 * -- the two latches FUN_8c06ed68 gates activation on. Wired 2026-08-12
 * (todo.md (178)): (177) recorded these as unmodelled "because the cleared
 * latch has no producer on this port", which was wrong. Its producer is
 * API[272] on bank 0xbe, and a real headless run on LICENCE_A03 makes exactly
 * that call ("set bank 0xbe bit 0x23 = 0"). It only looked producerless
 * because API[272] dropped every bit index >= 32, and every room id is one. */
#define ASB_BANK_ROOM_CLEARED 0xbe
#define ASB_BANK_ROOM_ARMED   0xbf

static void asb_room_enter(int room_id)
{
    AsbRoom *target = asb_room_find(room_id);
    if (target == g_asb_current_room) return;

    for (int i = 0; i < g_asb_room_count; i++)
        asb_room_set_enemies_active(&g_asb_rooms[i], 0);

    /* FUN_8c06ef30 arms the room before handing over to FUN_8c06ed68. */
    asb_cond_flag_set(ASB_BANK_ROOM_ARMED, room_id, 1);

    g_asb_current_room = target;
    if (!target) {
        fprintf(stderr, "[asb] enter_room: unknown room id=%d (treated as none)\n", room_id);
        return;
    }
    if (asb_cond_flag_get(ASB_BANK_ROOM_CLEARED, room_id)) {
        fprintf(stderr, "[asb] enter_room: room %d already cleared, no activation\n", room_id);
        return;
    }
    asb_room_set_enemies_active(target, 1);
    fprintf(stderr, "[asb] enter_room: room %d activated (%d enemies)\n", room_id, target->enemy_count);
}

static void api_563(asb_script_t *s)   /* [563] FUN_8c029f98  register_room(room_id, aux_int, aux_float) */
{
    float aux_float = asb_pop_float(s);
    int   aux_int   = asb_pop_int(s);
    int   room_id   = asb_pop_int(s);
    /*
     * aux_int RESOLVED 2026-08-16, todo.md (253), refined by (254): it is
     * the room's ENEMY-RESPAWN BUDGET. (253) called it a "clear quota" --
     * that is the effect, not the thing; the predicate that spends it,
     * FUN_8c06e9b0, turned out to be a respawn (it teleports a dead member
     * to one of the room's spawn points via FUN_8c058cfc, sets its facing,
     * primes it with the last-known-hero-position alert target, raises
     * condition flag 4, and returns 1). FUN_8c06e728 stores it twice:
     * room+0x440 keeps the registered value untouched, room+0x444 is the
     * live working copy, and right after the copy it does
     *
     *     if (room+0x444 != 0) room+0x444 += 2 * <games cleared>;
     *
     * where <games cleared> is _DAT_8c238738, the New Game Plus playthrough
     * counter (save offset 0x2c64). The working copy is then a SECOND,
     * independent gate on "room cleared": FUN_8c06f1e8 fires flag bank 0xbe
     * plus ASB event 0x22 only when *both* every member is down
     * (enemy+0x4c5c != 0) AND (!(room+0x478 & 2) || room+0x444 <= 0) --
     * i.e. a room counts as cleared only once it has run out of respawns.
     * The budget is spent at 0x8c06f31a (one per successful respawn, gated
     * by the room+0x470 timer), forced to 0 by FUN_8c06f020 alongside the
     * cleared flag, and re-loaded from room+0x440 at 0x8c06f406. So New
     * Game Plus literally means "every room throws two more waves at you
     * per completed playthrough".
     *
     * Note this is ENEMY respawn; it does not contradict the documented
     * finding that the game has no player checkpoint/autosave respawn.
     *
     * Still unmodeled HERE on purpose: this port has no games-cleared
     * counter and no respawn subsystem, so storing it would be dead state.
     * aux_float (room+0x448) remains untraced.
     */
    (void)aux_float; (void)aux_int;

    if (asb_room_find(room_id)) return;    /* dedupe; DC's append-only array allows repeats */
    if (g_asb_room_count >= ASB_MAX_ROOMS) {
        fprintf(stderr, "[asb] register_room: room table full (id=%d)\n", room_id);
        return;
    }
    AsbRoom *r = &g_asb_rooms[g_asb_room_count++];
    memset(r, 0, sizeof(*r));
    r->id = room_id;
}

static void api_564(asb_script_t *s)   /* [564] FUN_8c029fdc  reset_room_system */
{
    (void)s;
    g_asb_room_count = 0;
    g_asb_current_room = NULL;
}

static void api_565(asb_script_t *s)   /* [565] FUN_8c029ff4  register_room_trigger_point(room_id, floatB, floatC, radius?, floatE, grid_index, extra1, extra2) */
{
    /*
     * FUN_8c06e868's popped-argument-to-field mapping was genuinely
     * ambiguous in the decompile due to SH4 paired-single FPU-register
     * reconstruction (FPSCR_SZ-branch-dependent throughout). Re-derived it
     * by committing to the FPSCR_SZ==0 branch consistently -- the same
     * branch that gave semantically-correct results for register_room's
     * field mapping (cross-checked against FUN_8c06e728's unconditional
     * statements) -- and hand-tracing every CONCAT44 reassembly step:
     *
     *   pop order (chronological, matching this function): int, int, int,
     *   float, float, float, float, int -- 8 pops total, matching the
     *   existing stub's shape. In script push order (reverse of pop
     *   order) that's: room_id, floatB, floatC, floatD, floatE, grid_index,
     *   extra1, extra2 -- i.e. room_id is popped LAST (first pushed) and
     *   grid_index is the 3rd-from-last popped int.
     *
     *   FUN_8c06e868 stores 3 of the 4 floats (floatC, floatB, floatE, in
     *   that slot order) as the trigger point's position, evaluates it
     *   through FUN_8c0457d8/act_classify_point against grid[grid_index],
     *   and keeps the 4th float (floatD) as a separate scalar (radius?,
     *   unused here). grid_index==-1 means "use the currently-selected
     *   grid" (DAT_8c14d790 on the DC) -- this port has no such global
     *   selector, so -1 is treated as "skip classification, still
     *   register the room" rather than guessing at a default.
     */
    /* CORRECTED 2026-08-01. The float-to-field mapping above is the one the
     * comment itself flags as re-derived from an ambiguous FPSCR_SZ decompile;
     * measured against real data it is wrong. It made the position
     * (floatC, floatB, floatE), which for every trigger point in the game is
     * (0, something, 0) -- X and Z pinned to the origin, only the middle
     * component varying. The three floats are simply pushed in coordinate
     * order, and it is the *fourth* that is the leftover scalar.
     *
     * Established by classifying all 24 arrangements of the four floats
     * against the level's own loaded tree:
     *   S01_04_MOVIE, 5 rooms: only BCD and BED resolve all five, and they
     *     give cells 2,3,4,5,6 -- a 1:1 mapping onto five of the tree's six
     *     leaves. Every other arrangement resolves four or fewer.
     *   S22_GS, 12 trigger points: only BCD and BED resolve *any* of them,
     *     12/12; the other 22 arrangements land outside the tree every time.
     * BCD and BED differ only in the middle (Y) component, and they agree on
     * every sample -- these `_map` trees appear to split on vertical planes
     * only, so Y does not affect the walk. floatC is chosen because it keeps
     * the three floats in push order; if a tree with a horizontal split ever
     * turns up, that is the one assumption here still worth re-testing. */
    int   pop1 = asb_pop_int(s);    /* extra2 */
    int   pop2 = asb_pop_int(s);    /* extra1 */
    int   pop3 = asb_pop_int(s);    /* grid_index */
    float pop4 = asb_pop_float(s);  /* floatE -> the leftover scalar (radius?) */
    float pop5 = asb_pop_float(s);  /* floatD -> point[2]  (Z) */
    float pop6 = asb_pop_float(s);  /* floatC -> point[1]  (Y, see above) */
    float pop7 = asb_pop_float(s);  /* floatB -> point[0]  (X) */
    int   room_id = asb_pop_int(s);
    (void)pop1; (void)pop2; (void)pop4;

    int grid_index = pop3;
    float point[3] = { pop7, pop6, pop5 };

    AsbRoom *r = asb_room_find(room_id);
    if (!r) {
        fprintf(stderr, "[asb] register_room_trigger_point: unknown room id=%d\n", room_id);
        return;
    }
    if (r->trigger_count >= ASB_MAX_ROOM_TRIGGERS) {
        fprintf(stderr, "[asb] register_room_trigger_point: room %d trigger table full\n", room_id);
        return;
    }
    if (grid_index < 0) {
        fprintf(stderr, "[asb] register_room_trigger_point: room %d, grid_index=-1 (no current-grid "
                "selector on this port) -- point registered without a classified cell\n", room_id);
        return;
    }

    int cell_id = asb_trigger_grid_classify(grid_index, point);
    if (cell_id < 0) {
        /* Either grid[grid_index] isn't loaded, or the point lands in no leaf
         * of it. Both must be refused: storing such a trigger gives it a cell
         * id that every "outside" query also produces, so the room would claim
         * the player from anywhere. Real case -- S01_04_MOVIE registers rooms
         * 37..40 at points outside grid[0], and while these were stored as
         * cell 0 all four matched at once and cycled enter_room ~1900x/sec. */
        fprintf(stderr, "[asb] register_room_trigger_point: room %d, grid[%d] gave no cell "
                "(not loaded, or point outside every leaf) -- skipping\n",
                room_id, grid_index);
        return;
    }
    AsbRoomTrigger *t = &r->triggers[r->trigger_count++];
    t->grid_index = grid_index;
    t->cell_id = cell_id;
    t->point[0] = point[0];
    t->point[1] = point[1];
    t->point[2] = point[2];
    g_asb_room_selftest_done = 0;      /* new data -- re-check on the next frame */
    fprintf(stderr, "[asb] register_room_trigger_point: room %d <- grid[%d] cell=%d\n",
            room_id, grid_index, cell_id);
}

static void api_566(asb_script_t *s)   /* [566] FUN_8c02a074  assign_enemy_to_room(room_id, enemy, start_dormant) */
{
    /* Confirmed 2026-07-31, previously uncited. FUN_8c02a074 pops 3 ints
     * and calls FUN_8c06ecc8(pop3, pop2, pop1), which: resolves pop3 to a
     * room record via FUN_8c06e6d4; sets the enemy's `*enemy` and its
     * `enemy[7]+3` visibility byte -- the same +3 byte API[21]/hide_object
     * writes -- to 1 iff that room is the current one (`DAT_8c14b40c`),
     * else 0; stores `(pop1 == 0)` into `enemy[0x1317]`/`[0x1318]`, i.e.
     * the third argument is "start dormant"; appends the enemy to the
     * room's own list at `room+0x450` with the count at `room+0x44c`; and
     * finally force-sets `enemy[0x1317] = 1` when condition-flag bank 0xbe
     * is set for that room.
     *
     * Corrected 2026-08-12 (todo.md (177)) on two points:
     *
     *  - `enemy[0x1317]` is not a separate "dormant marker": 0x1317 * 4 ==
     *    0x4c5c, i.e. it IS `enemy+0x4c5c`, the field the room-clear check
     *    (FUN_8c06f084) counts and that FUN_8c0e66c4 sets to 1 when a member
     *    is removed. One field, one meaning: **"this member is out of play"**.
     *    So `start_dormant == 0` does not mean "unmanaged", it means "assign
     *    it already spent".
     *  - bank 0xbe is not "room manually disabled" but **"room cleared"** --
     *    set by FUN_8c06f020 and by the event-0x22 producer the moment the
     *    last member goes down; bank 0xbf is the matching **"room armed"**
     *    latch, an enable rather than a disable, set by enter_room
     *    (FUN_8c06ef30) and API[572] (FUN_8c06e800), both only when 0xbe is
     *    clear. Both live in the persistent flag store (FUN_8c070f98 /
     *    FUN_8c07100c), so a cleared room stays cleared across a save.
     *
     * Wired 2026-08-12 (todo.md (178)) -- (177) claimed the cleared latch had
     * no producer on this port and left it out. That was wrong: its producer is
     * API[272] writing bank 0xbe, which was being dropped because every room id
     * is a bit index >= 32. The assign-time force-set below is live now. What
     * still has no producer is the *engine-side* clear (event 0x22's, which
     * needs the enemy +0x4c5c field) -- scripts set it themselves at 28 sites
     * in 12 scripts, so the latch is fed either way. */
    int start_dormant = asb_pop_int(s);
    int enemy_handle  = asb_pop_int(s);
    int room_id       = asb_pop_int(s);

    AsbRoom *r = asb_room_find(room_id);
    if (!r) {
        fprintf(stderr, "[asb] assign_enemy_to_room: unknown room id=%d\n", room_id);
        return;
    }
    if (r->enemy_count >= ASB_MAX_ROOM_ENEMIES) return;

    int idx = r->enemy_count++;
    r->enemy_slot[idx]    = enemy_handle;
    r->enemy_dormant[idx] = (start_dormant != 0);

    /* FUN_8c06ecc8's last two lines: an enemy assigned to an already-cleared
     * room is force-marked spent, so re-entering that room never revives it. */
    if (asb_cond_flag_get(ASB_BANK_ROOM_CLEARED, room_id))
        r->enemy_dormant[idx] = 0;

    /* The DC deactivates unconditionally here too and only switches the enemy
     * back on when the room it was assigned to is already the current one --
     * the start_dormant value plays no part in that decision. */
    GameObject *obj = asb_resolve_obj(enemy_handle);
    if (obj) obj->render_mode = (r == g_asb_current_room) ? 0 : 2;
}

static void api_567(asb_script_t *s)   /* [567] FUN_8c02a0b0  enter_room(room_id) — explicit scripted room transition */
{
    int room_id = asb_pop_int(s);

    if (room_id == -1) {                       /* FUN_8c06ef30: no activation at all */
        g_asb_current_room = NULL;
        return;
    }
    asb_room_enter(room_id);
}

/* Per-frame ambience-zone event dispatcher -- the other half of
 * FUN_8c04ec14 (see asb_room_check_triggers just below for its
 * room-trigger half). Ground-truthed by reading FUN_8c04ec14 in full:
 *
 *   iVar1 = FUN_8c0457d8(DAT_8c148cbc, &player_pos);      // classify
 *   if (DAT_8c14a20c != 0 && iVar1 != DAT_8c14a20c)
 *       for each script: dispatch(script, event=10, DAT_8c14a20c, 0);
 *   if (iVar1 != 0)
 *       for each script: dispatch(script, event=9, iVar1, 0);
 *   DAT_8c14a20c = iVar1;
 *
 * FUN_8c0457d8(handle, pos) is confirmed (read in full) to be a thin
 * wrapper: `return handle ? FUN_8c045818(handle, pos, *(handle+0xc)) : 0`
 * -- i.e. exactly act_classify_point() on the tree the handle refers to.
 * FUN_8c02503c (API[226]'s real function) writes its loaded tree straight
 * into DAT_8c148cbc, confirming g_ambience_zone_tree here *is* that same
 * tree, not a different/unrelated one.
 *
 * So: event 9 fires every frame the player is inside a non-zero zone (arg
 * = current zone id), event 10 fires once on the frame a *different* zone
 * is entered (arg = the zone just left). Faithful port of that dispatch
 * shape; the `iVar1==0xff -> _DAT_8c2e1d6c=1` side effect in the original
 * is a separate, unidentified global and deliberately not reproduced here
 * (would be inventing behavior, not porting it). Call once per frame with
 * the player/camera position, alongside asb_room_check_triggers. */
static int g_ambience_zone_prev = 0;

void asb_ambience_zone_dispatch_events(const float pos[3])
{
    if (!g_ambience_zone_loaded || !g_asb_manager) return;

    int zone = act_classify_point(&g_ambience_zone_tree, pos);
    if (zone == ACT_CELL_NONE) zone = 0;   /* outside every leaf == no zone,
                                            * which is the 0 this already used
                                            * before that case got its own
                                            * sentinel -- behaviour unchanged */

    if (g_ambience_zone_prev != 0 && zone != g_ambience_zone_prev) {
        /* DAT_8c14a160, read back by API[228]. The original assigns it here,
         * inside this same branch, so it tracks zone-to-zone transitions only
         * and stays put when a zone is entered from zone 0. */
        g_asb_zone_transition = zone;
        asb_manager_dispatch_all(g_asb_manager, 10, (uint32_t)g_ambience_zone_prev, 0);
    }
    if (zone != 0) {
        asb_manager_dispatch_all(g_asb_manager, 9, (uint32_t)zone, 0);
    }
    g_ambience_zone_prev = zone;
}

/* Per-frame ActionPoint-zone event dispatcher -- the API[464] tree's half
 * of FUN_8c04ec14 (see asb_ambience_zone_dispatch_events just above for
 * the sibling DAT_8c148cbc half). Faithful to the dispatch shape only
 * (event 0x17/23, arg = zone id, fires every frame the zone is non-zero
 * -- no "on change" gating in the original, unlike event 9/10 above);
 * the internal ActionPoint activation pool that shares this classify
 * call in the original is not ported (no consumer exists on this port --
 * see the long comment on asb_actionpoint_zone_classify). Also skips the
 * original's `DAT_8c14b498 & 0x20` gate, an unmodeled global this port
 * has no equivalent for (same deliberate simplification already applied
 * to the ambience-zone dispatcher's unmodeled `DAT_8c148d2c` guard). */
void asb_actionpoint_zone_dispatch_events(const float pos[3])
{
    if (!g_actionpoint_zone_loaded || !g_asb_manager) return;

    int zone = act_classify_point(&g_actionpoint_zone_tree, pos);
    if (zone == ACT_CELL_NONE) zone = 0;   /* as in the ambience dispatcher */
    if (zone != 0) {
        asb_manager_dispatch_all(g_asb_manager, 0x17, (uint32_t)zone, 0);
    }
}

/* Per-frame automatic room-trigger detector -- the missing piece flagged
 * in Follow-up 3/4: FUN_8c04ec14's room-trigger half (separate from its
 * ambience-zone half above). For every registered trigger point on every
 * room, re-classify `pos` against that trigger's grid; if the result
 * matches the cell the trigger point was originally registered into, the
 * player has entered that room's zone -- transition via the same
 * asb_room_enter() core enter_room() uses. Call once per frame with the
 * player/camera position. */
static int asb_room_matches(const AsbRoom *r, const float pos[3])
{
    for (int j = 0; j < r->trigger_count; j++) {
        const AsbRoomTrigger *t = &r->triggers[j];
        if (asb_trigger_grid_classify(t->grid_index, pos) == t->cell_id)
            return 1;
    }
    return 0;
}

/* One-shot check that the registered rooms are actually separable.
 *
 * The room system is driven by the camera target (see game_main.c), so in a
 * short scripted run nothing moves and none of it is ever exercised -- which
 * is exactly how three defects sat unnoticed in it (todo.md entries 31, 33).
 * This walks each room's own trigger points back through the same matching
 * the per-frame check uses and reports whether each one selects the room it
 * belongs to. Same idiom as load_collision_resource's segment-query self-test.
 *
 * A point resolving to a *different* room is not necessarily a bug: rooms may
 * legitimately share a grid cell, and then the first registered one wins by
 * the incumbent/first-match rule. It is reported so the case is visible rather
 * than silently deciding gameplay. */
static void asb_room_selftest(void)
{
    int points = 0, own = 0, other = 0;

    for (int i = 0; i < g_asb_room_count; i++) {
        AsbRoom *r = &g_asb_rooms[i];
        for (int j = 0; j < r->trigger_count; j++) {
            points++;

            AsbRoom *winner = NULL;
            for (int k = 0; k < g_asb_room_count; k++)
                if (asb_room_matches(&g_asb_rooms[k], r->triggers[j].point)) {
                    winner = &g_asb_rooms[k];
                    break;
                }

            if (winner == r) {
                own++;
            } else {
                other++;
                fprintf(stderr, "[asb] room self-test: room %d's trigger %d (cell %d) selects "
                        "room %d instead\n", r->id, j, r->triggers[j].cell_id,
                        winner ? winner->id : -1);
            }
        }
    }

    if (points)
        fprintf(stderr, "[asb] room self-test: %d room(s), %d trigger point(s), "
                "%d select their own room, %d do not\n",
                g_asb_room_count, points, own, other);
}

void asb_room_check_triggers(const float pos[3])
{
    if (!g_asb_room_selftest_done) {
        g_asb_room_selftest_done = 1;
        asb_room_selftest();
    }

    /* Incumbent wins. Without this the current room was skipped outright, so
     * whenever a second room also matched, that one took over -- and next
     * frame the first took it back. Not DC-derived: the original's loop shape
     * is unverified here, and with well-formed data no two rooms match at
     * once anyway (that only happened via the cell-0 conflation fixed in
     * act_classify_point). This is a defensive tie-break, cheap enough to
     * keep so bad data degrades to "stays put" instead of thrashing. */
    if (g_asb_current_room && asb_room_matches(g_asb_current_room, pos))
        return;

    for (int i = 0; i < g_asb_room_count; i++) {
        AsbRoom *r = &g_asb_rooms[i];
        if (r == g_asb_current_room) continue;
        if (asb_room_matches(r, pos)) {
            asb_room_enter(r->id);
            return;             /* first match wins; don't keep re-entering */
        }
    }
}

static void api_568(asb_script_t *s)   /* [568] replace_room(new_room_id, old_room_id) (tentative) — FUN_8c02a0d8 -> FUN_8c06f068 */
{
    /* DC: pops 2 ints (A, B — VM order means A=first script-pushed arg,
     * B=second), forwards to FUN_8c06f068(B, A), which calls
     * `FUN_8c06f020(A)` ("disable_room": sets the confirmed room
     * "manually-disabled" bank `0xbe` for room A, and if A is the
     * current room — `DAT_8c14b40c` — deactivates it via the confirmed
     * `FUN_8c06ed68(0)`) followed by `FUN_8c06e800(B)` — **the exact
     * function `API[572]`/`unlock_room` above wraps**. Reads as a paired
     * room-replacement/transition call: disable room A (kicking the
     * player out if currently in it), then unlock room B. The "new vs
     * old" argument-order framing is inference from the disable-then-
     * unlock sequencing, not confirmed by a string. 13 real corpus call
     * sites across 6 scripts, e.g. S22_GS_AS.ASB (Gas Station level) —
     * fits swapping which service-bay/room is active as the level
     * progresses. Ground-truthed via FUN_8c02a0d8/FUN_8c06f068/
     * FUN_8c06f020; see API[572] above for the shared unlock half. No
     * such room system exists on this port, so the existing 2x
     * asb_pop_int shape is already correct (label-only fix). */
    asb_pop_int(s);
    asb_pop_int(s);
}

static void api_569(asb_script_t *s)   /* [569] configure_room_extra(room_id, val1, val2) (tentative) — FUN_8c02a108 -> FUN_8c06f594 */
{
    /* DC: pops 3 ints (room_id + 2 values), forwards them to
     * FUN_8c06f594, which calls the confirmed room-lookup
     * `FUN_8c06e6d4(room_id)` (part of the already fully ground-truthed
     * room/zone system just above — see its comment block) and, if
     * found, writes the 2 values into `room+0x474`/`room+0x478` — two
     * more room-record fields beyond the ones `register_room`/`API[563]`
     * already models (`room+0x110`/`0x111`/`0x112`, also unmodeled).
     * `API[571]` targeting the sibling `FUN_8c06ef70` sets a 3rd adjacent
     * field at `room+0x47c`. Exact semantics of this trio not confirmed
     * by any string. No return value. Ground-truthed via FUN_8c02a108 ->
     * FUN_8c06f594 -> FUN_8c06e6d4 (todo.md's "Block 2 deep pass, batch
     * 28" find). No such room field is modeled on this port, so pop the
     * 3 values (previous stub popped nothing — same bug class as
     * API[397] etc.). */
    asb_pop_int(s);
    asb_pop_int(s);
    asb_pop_int(s);
}

static void api_570(asb_script_t *s)   /* [570] FUN_8c02a144  mark_entity_active(ptr, notify_flag) (tentative, low confidence) */
{
    /* DC: pops (ptr, notify_flag), forwards to FUN_8c06e948(ptr,
     * notify_flag). CORRECTION to what its CALL_API-table position
     * suggests: despite sitting right between the confirmed room-field
     * cluster `API[568]`/`API[569]`/`API[571]`/`API[572]` (all of which
     * share the identical 2-int-pop wrapper shape), `FUN_8c06e948` does
     * NOT call the confirmed room-id-to-pointer resolver `FUN_8c06e6d4`
     * that every one of those siblings goes through first — it uses its
     * first argument directly as a struct pointer (`*ptr = 1;` then
     * doubles a double-precision field at `ptr+0x4bb4`). That rules out
     * "room_id" as the first argument's type (room_id is a small int
     * requiring resolution, not a raw pointer) — so this is very likely
     * a *different* target entirely (an object handle, or a pointer the
     * script obtained from an earlier call and is passing through
     * directly), and its table-index adjacency to the room cluster is
     * coincidental. Also calls `FUN_8c123e20()` (no args, unexamined
     * global side effect) unconditionally, and conditionally
     * `FUN_8c05ddcc(ptr, 4)` (an unexamined type-4 notify/event call) if
     * `notify_flag != 0`. 8 real corpus call sites (S22_GS/S27_HQ_3,
     * same level cluster as the room-field siblings, which is likely
     * why it was assumed to be part of that family). Ground-truthed via
     * FUN_8c02a144/FUN_8c06e948, but the pointer's target struct is NOT
     * identified — flagged low confidence pending further tracing. No
     * such struct exists on this port, so pop the 2 values (previous
     * stub already did this correctly — label-only fix). */
    asb_pop_int(s);
    asb_pop_int(s);
}

static void api_571(asb_script_t *s)   /* [571] set_room_extra_field_47c(room_id, value) (tentative) — FUN_8c02a174 -> FUN_8c06ef70 */
{
    /* DC: pops 2 ints (room_id, value), forwards them to FUN_8c06ef70,
     * the 3rd sibling of `API[569]`/`configure_room_extra` — same
     * confirmed room-lookup `FUN_8c06e6d4`, writes into `room+0x47c`.
     * See `API[569]`'s comment for the full room-system ground-truth
     * trail. No return value. Ground-truthed via FUN_8c02a174 ->
     * FUN_8c06ef70 -> FUN_8c06e6d4. No such room field is modeled on
     * this port, so pop the 2 values (previous stub popped nothing —
     * same bug class as API[397] etc.). */
    asb_pop_int(s);
    asb_pop_int(s);
}

static void api_572(asb_script_t *s)   /* [572] unlock_room (tentative) — FUN_8c02a1a4 -> FUN_8c06e800 */
{
    /* DC: pops 1 int (room_id), forwards to FUN_8c06e800, which closes a
     * gap this project's own room/zone-system comment block (near
     * API[563]-[567]) had flagged as "not traced": checks bank `0xbe`
     * (a room "manually-disabled" override, via the confirmed generic
     * bitfield getter `FUN_8c07100c`) and, if clear, **sets** bank
     * `0xbf` (a room "unlocked" latch, via the confirmed generic
     * bitfield setter `FUN_8c070f98`) for `room_id`, then sets
     * `DAT_8c14b414 = 0xffffffff`. That global is the confirmed dirty-
     * check cache the per-frame room-auto-transition scanner
     * (`FUN_8c06f084`) compares against the player's current grid-cell
     * classification (`DAT_8c14d794`) to decide whether to re-scan room
     * trigger points — `0xffffffff` is the same "force a re-scan next
     * frame" sentinel the confirmed `reset_room_system`/`API[564]`
     * (`FUN_8c06e844`) also writes. Net effect: unlocking a room
     * immediately makes the auto-transition system re-check whether the
     * player is already standing in its trigger zone. 19 real corpus
     * call sites across 12 scripts, e.g. LICENCE_A03.ASB — fits each
     * license-test stage unlocking the next. Ground-truthed via
     * FUN_8c02a1a4/FUN_8c06e800/FUN_8c06f084/FUN_8c06e844. No such room
     * system exists on this port, so pop the value to keep the stack
     * balanced (previous stub already did this correctly — label-only
     * fix). */
    asb_pop_int(s);
}

static void api_573(asb_script_t *s)   /* [573] FUN_8c02a1cc  copy_room_data(dest_room_id, src_room_id) (tentative) */
{
    /* DC: pops 2 ints, forwards to FUN_8c06efb0 — a 6th confirmed
     * member of the room-field cluster alongside `API[568]`/`[569]`/
     * `[571]`/`[572]`, and unlike `API[570]` (this session's earlier
     * self-caught correction), this one DOES go through the confirmed
     * room-id-to-pointer resolver `FUN_8c06e6d4` for BOTH arguments —
     * confirming both really are room ids. Copies a count-prefixed
     * array of 0x24-byte (9-int) records from the source room's struct
     * into the destination room's struct (`memcpy` per record, up to
     * the source's own stored count), then copies the count itself —
     * a straightforward "clone this room's record array onto another
     * room" operation. 7 real corpus call sites e.g. `S22_GS.ASB`/
     * `S27_HQ_3.ASB`. Ground-truthed via FUN_8c02a1cc/FUN_8c06efb0/
     * FUN_8c06e6d4. No such room-data-copy system exists on this port,
     * so pop the 2 values (previous stub already did this correctly —
     * label-only fix). */
    asb_pop_int(s); asb_pop_int(s);
}

static void api_574(asb_script_t *s)   /* [574] FUN_8c02a1fc  add_patrol_halt_point */
{
    /* DC: pops 3 floats + 1 ref (path name); resolves the name via
     * `FUN_8c0a1c68(&DAT_8c24fa04, name)` -- **`&DAT_8c24fa04` is the
     * confirmed registered-patrol-path table** this doc's `API[173]`/
     * `spawn_enemy` writeup already cited by its own "Too many patrol
     * paths"/"Too many halt points" error strings without having
     * traced this specific API to them -- **now closed**: `FUN_8c07ab84`
     * is unmistakably that exact function, confirmed via those 2 real
     * error strings verbatim (`"Too many halt points in patrol
     * path..."` at a per-path cap of `0x14`=20, `"Too many patrol
     * paths. Increase MAX_PATROL_PATHS..."` at a cap of `8`). It
     * transforms the popped position via `FUN_8c0a1d7c(path, pos)` and
     * appends it to that path's own halt-point array. This is the
     * real **"add a halt point (a spot where a patrolling enemy stops)
     * to a named patrol path"** call -- the concrete authoring-time
     * counterpart to the already-ground-truthed runtime patrol-path
     * consumers (`Patrol`/`Guard`/etc. goal handlers). **34 real corpus
     * call sites concentrated in only 3 scripts** (~11/script,
     * consistent with authoring many halt points for a few specific
     * patrol routes). Ground-truthed via FUN_8c02a1fc/FUN_8c0a1c68/
     * FUN_8c07ab84. That table isn't modeled on this port, so pop the
     * 4 values to keep the stack balanced (previous stub popped
     * nothing — same bug class as
     * API[397] etc.). */
    asb_pop_float(s);
    asb_pop_float(s);
    asb_pop_float(s);
    asb_pop_ref(s);
}

static void api_575(asb_script_t *s)   /* [575] FUN_8c02a5c0  init_or_update_player_contact_slots (tentative) */
{
    /* DC: pops 1 int; if nonzero, either inits (FUN_8c0cace2, API[410]'s
     * target) or per-frame-updates (FUN_8c0cada8, API[411]'s target)
     * all 9 physics slots on the *player object handle* itself
     * (_DAT_8c2e1a38 + 0x188, same 0xa4-byte stride as API[410]/[411]'s
     * bike wheel array) — revises the batch-22 finding from "2 wheels"
     * to a 9-point suspension/contact-physics model. **RECONCILED**
     * (post-100%-milestone deep pass): `object+0x188` is confirmed
     * generic — it's a POINTER (not an inline array) to a separately-
     * allocated `0xa4`-byte-stride sub-slot table, reused per object
     * TYPE for different purposes: bike objects use it for per-wheel
     * physics (`API[410]`/`[411]`, indexed by wheel), the player object
     * uses it here for 9 simultaneous contact/suspension points, and
     * (see `API[604]`-`[606]` below) enemy objects use the SAME field
     * for named sub-slot lookups via a `+0x9c` sub-pointer's `+0x134`
     * name field — not a coincidence or naming clash, genuine engine-
     * wide code reuse of one generic "N attached sub-components" slot
     * mechanism, with slot count/semantics varying by which subsystem
     * populated it for that object. Ground-truthed via FUN_8c02a5c0/
     * FUN_8c027df4/FUN_8c0ca314 (todo.md's "Block 2 deep pass, batch
     * 28" find, now closed). No such physics model exists on this
     * port, so pop the value to keep the stack balanced (previous stub
     * already did this correctly — label-only fix). */
    asb_pop_int(s);
}

static void api_576(asb_script_t *s)   /* [576] FUN_8c02a25c  save_state_to_slot(slot) (tentative) */
{
    /* DC: pops 1 int (slot index), forwards to FUN_8c071d88 — now
     * traced: copies 5 fixed globals (`DAT_8c14b438`-`448`) into a
     * `0x14`-byte-stride slot array indexed by the popped value — a
     * "save current state into slot N" call. `API[577]` below is the
     * exact inverse (restore + commit). Ground-truthed via
     * FUN_8c02a25c/FUN_8c071d88. No such save-slot system exists on
     * this port, so pop the value (previous stub already did this
     * correctly — label-only fix). */
    asb_pop_int(s);
}

static void api_577(asb_script_t *s)   /* [577] FUN_8c02a284  restore_state_from_slot(slot) (tentative) */
{
    /* DC: pops 1 int (slot index), forwards to FUN_8c071de8 — the
     * exact inverse of `API[576]` above: copies the `0x14`-byte-stride
     * slot back into the same 5 globals (`DAT_8c14b438`-`448`), then
     * calls `FUN_8c071618()` to apply/commit the restored state
     * (untraced this pass). A "restore and apply a previously saved
     * state" call — plausibly a camera or gameplay-mode preset stack.
     * Ground-truthed via FUN_8c02a284/FUN_8c071de8. No such save-slot
     * system exists on this port, so pop the value (previous stub
     * already did this correctly — label-only fix). */
    asb_pop_int(s);
}

static void api_578(asb_script_t *s)   /* [578] FUN_8c02a2ac  register_collision_zone_value(mesh_idx, x,y,z, value) (tentative) */
{
    /* DC: pops int, float, float, float, int (5 total, in that call
     * order — re-counted via this session's automated pop/push audit,
     * tools/pop_push_audit.py; the original implementation undercounted
     * the float run by one), forwards to FUN_8c071e50 — now traced:
     * looks up a position against a collision-mesh handle selected
     * from an array (`&DAT_8c148cc0`, indexed by the popped mesh
     * index) via `FUN_8c0457d8` — the confirmed collision/room-lookup
     * function this session's own `API[245]` writeup already traces to
     * the per-frame room-membership tracker (`FUN_8c04ec14`) — and, if
     * a zone match is found, registers `(value, mesh_idx)` into an
     * 8-byte-stride table at that zone's resolved index. Reads as
     * "stamp a value onto a specific collision zone of a chosen mesh."
     * `API[579]` below is a related sibling operating on the same
     * table family, not individually traced this pass. Ground-truthed
     * via FUN_8c02a2ac/FUN_8c071e50/FUN_8c0457d8. No such collision-
     * zone system exists on this port, so pop the correct shape
     * (previous stub already did this correctly — label-only fix). */
    asb_pop_int(s);
    asb_pop_float(s);
    asb_pop_float(s);
    asb_pop_float(s);
    asb_pop_int(s);
}

static void api_579(asb_script_t *s)   /* [579] FUN_8c02a304  update_saved_state_vector(x,y,z,w) (tentative) */
{
    /* DC: pops 4 floats + 1 int (5 total — re-counted via this session's
     * automated pop/push audit, tools/pop_push_audit.py; the original
     * implementation undercounted the floats by one), forwards to
     * FUN_8c071ea4 — traced further: NOT the collision-zone table
     * `API[578]` uses; this one directly reads and rewrites
     * `DAT_8c14b438` — the SAME 5-field state block `API[576]`/`[577]`'s
     * save/restore-slot pair operates on — via a chain of squaring/
     * multiply vector-math steps (heavy FPSCR single/double-precision
     * branching obscures the exact per-field formula). Reads as "update
     * the live copy of that saved-state vector in place" rather than a
     * save or restore. Ground-truthed via FUN_8c02a304/FUN_8c071ea4
     * (cross-referenced against `API[576]`'s own global). No such state
     * exists on this port, so pop the correct shape (previous stub
     * already did this correctly — label-only fix). */
    asb_pop_float(s);
    asb_pop_float(s);
    asb_pop_float(s);
    asb_pop_float(s);
    asb_pop_int(s);
}

static void api_580(asb_script_t *s)   /* [580] FUN_8c02a35c  set_special_ui_mode (tentative) */
{
    /* DC: pops 1 int, writes it directly into the global DAT_8c14a230
     * (bare flag-setter, no return value). Only 3 functions reference
     * that global corpus-wide: itself, and 2 readers --
     * FUN_8c04dc12 (a per-frame subsystem dispatcher: bike controller,
     * license-race checkpoints, etc.) which runs an extra function
     * FUN_8c04b9f8 (an FPU-mangled matrix/transform routine, not
     * further traced) whenever the flag is non-zero; and FUN_8c04ddb4
     * (a debug-overlay function gated on a separate bitflag,
     * DAT_8c14b498 & 0x40) which instead SKIPS its whole HUD/gadget-
     * wheel-tick block (font/digit HUD renderer, the already-traced
     * ~900-line gadget-wheel handler FUN_8c0ae260, plus 3 others) only
     * when this flag IS zero. Net effect: setting DAT_8c14a230 suppresses
     * the normal per-frame HUD/gadget-wheel tick in favor of an
     * alternate per-frame routine -- plausibly a script-driven "enter
     * special UI mode" switch (e.g. a scripted terminal/console/hacking
     * minigame taking over the screen). All 34 real corpus call sites
     * (across 12 scripts) are Gas Station/HQ/Mall Sewer/Bank level
     * scripts, levels already known for scripted terminal/console set-
     * pieces. No dedicated setter-then-clearer pair was found in this
     * pass, so this may be a general on/off toggle rather than a strict
     * enter/exit call. Ground-truthed via FUN_8c02a35c/FUN_8c04dc12/
     * FUN_8c04ddb4. No such UI-mode-suppression system exists on this
     * port, so pop the 1 value to keep the stack balanced (previous
     * stub already did this correctly -- label-only fix). */
    asb_pop_int(s);
}

static void api_581(asb_script_t *s)   /* [581] FUN_8c02a37c  dynamic_head_mode2_direct(a,b,c,d) (tentative) */
{
    /* DC: pops 4 ints, forwards them to FUN_8c019c84 — the same
     * function targeted by the "Dynamic Head mode" API (batch-1's
     * GASPIPE_100 example object lead), mode 2 called directly here
     * (the same mode value API[187]/set_dynamic_head_mode specifically
     * disallows); relationship not fully resolved. Pushes 1 int result.
     * Ground-truthed via FUN_8c02a37c (todo.md's "Block 2 deep pass,
     * batch 7" find). No head-tracking system exists on this port, so
     * pop the 4 values and push a 0 sentinel (previous stub did neither
     * — same bug class as API[397] etc.). */
    asb_pop_int(s);
    asb_pop_int(s);
    asb_pop_int(s);
    asb_pop_int(s);
    asb_push_int(s, 0);
}

static void api_582(asb_script_t *s)   /* [582] FUN_8c02a3cc  launch_redwood_qte */
{
    /* Completing a trace a prior session left as "untraced": FUN_8c0c2cb8
     * loads 3 animation clips (via the same FUN_8c049c4c lookup used
     * elsewhere for AOA clips) named "Lab_RedFight"/"Lab_RedFightDie"/
     * "Lab_RedFightWin", then creates 4 UI widgets (the confirmed generic
     * widget-creation call FUN_8c09934a, same family as the other puzzle
     * launchers) named "Interface_Redwood_redwood_arrow_down"/"_left"/
     * "_right"/"_button_a". A directional-arrow + button-A quick-time-
     * event sequence for a fight/boss animation -- "Redwood" from
     * todo.md's puzzle-family list (a character named "Hank Redwood" is
     * separately referenced elsewhere in the corpus, s_Hank_Redwood).
     * Takes no VM operand, forwards the calling script's own pointer.
     * Correct empty pop/push shape already. No menu/HUD widget or QTE
     * system exists on this port, so this stays a no-op. */
    (void)s;
}

static void api_583(asb_script_t *s)   /* [583] FUN_8c02a3e0  quest_get */
{
    /* DC: takes no VM operand — calls FUN_8c0c333a() (a genuine
     * void(void) that pokes some globals and returns 0 or 1 via C
     * return) and pushes that return value via FUN_8c0dc18a. Ground-
     * truthed via FUN_8c02a3e0. Fixed a real bug: the previous stub had
     * this exactly backwards (popped 1 int, pushed nothing) — same
     * "pop vs. push swapped" class as API[456]/menu_get_result above.
     * Push a 0 placeholder (real value needs FUN_8c0c333a's untraced
     * globals, not modeled here). */
    asb_push_int(s, 0);
}

static void api_584(asb_script_t *s)   /* [584] init_fake_soldier_pool(count) — FUN_8c02a408 -> FUN_8c07039c */
{
    /* DC: pops 1 int (count), forwards it to FUN_8c07039c, the pool-init
     * counterpart of API[585]/spawn_fake_soldier: arena-allocates
     * count*0x98 bytes (152 bytes/entry, same stride API[585]'s todo.md
     * entry documents), resets the live-count DAT_8c14b41c to 0 and
     * stores the capacity in DAT_8c14b420 — the exact pair spawn_fake_
     * soldier's FUN_8c07043c later checks against ("Too many fake
     * soldiers created!"). No return value. Ground-truthed via
     * FUN_8c02a408 -> FUN_8c07039c -> FUN_8c07043c (todo.md's "Block 2
     * deep pass, batch 29" find, connected to the API[585] fake-soldier
     * cluster this session). Pop the value (previous stub popped nothing
     * — same bug class as API[397] etc.). */
    asb_pop_int(s);
}

static void api_585(asb_script_t *s)   /* [585] FUN_8c02a430  spawn_fake_soldier */
{
    /* DC: pops 8 floats (position + rotation), forwards them to
     * FUN_8c07043c — the third lightweight-actor tier's spawner: a fixed
     * pool of decorative "fake soldiers" (152 bytes/entry, hard-errors
     * "Too many fake soldiers created!" when full), plausibly garrison/
     * crowd dressing or a diversion/decoy mechanic. Pushes the new
     * pool-slot handle. Ground-truthed via FUN_8c02a430 (todo.md's
     * "Block 2 deep pass, batch 2" find). That pool isn't modeled on
     * this port, so pop the 8 values and push a -1 "no handle" sentinel
     * instead of leaving the stack unbalanced (previous stub did
     * neither — same bug class as API[397] etc.). */
    for (int i = 0; i < 8; i++) asb_pop_float(s);
    asb_push_int(s, -1);
}

static void api_586(asb_script_t *s)   /* [586] FUN_8c02a4c8  attach_laser_sight */
{
    /* DC: pops 1 float + 5 ints, forwards them to FUN_8c07053c — the
     * laser-sight weapon-attachment system: a fixed 72-byte-stride pool
     * (hard-errors "Too many laser sights" when full) that registers a
     * laser-sight record onto a weapon/enemy record and initializes its
     * transform, plausibly a targeting-laser combat-telegraph mechanic
     * for armed enemies. Ground-truthed via FUN_8c02a4c8 (todo.md's
     * "Block 2 deep pass, batch 14" find). No weapon-attachment system
     * exists on this port, so pop the 6 values to keep the stack
     * balanced (previous stub popped nothing — same bug class as
     * API[397] etc.). */
    asb_pop_float(s);
    asb_pop_int(s); asb_pop_int(s); asb_pop_int(s); asb_pop_int(s); asb_pop_int(s);
}

static void api_587(asb_script_t *s)   /* [587] FUN_8c02a52c  set_object_field_0x4c(object_ptr, value) (tentative) */
{
    /* DC: pops (value, object_ptr), writes value as a float into
     * object+0x4c — a generic field setter, object type unclear.
     * Ground-truthed via FUN_8c02a52c (todo.md's "Block 2 deep pass,
     * batch 29" find). Pop the 2 values (previous stub popped nothing —
     * same bug class as API[397] etc.). */
    asb_pop_int(s);
    asb_pop_int(s);
}

static void api_588(asb_script_t *s)   /* [588] FUN_8c02a558  register_tracked_sightline(x1,y1,z1, x2,y2,z2) -> handle (tentative, corrected) */
{
    /* DC: pops 6 floats (2 world-space points — a "from"/"to" pair),
     * forwards them (via 2 stack buffers) to FUN_8c098864 — now fully
     * traced (was untraced when this stub was first labeled): appends
     * `(from, to)` to a growable array (`_DAT_8c24a388` count/index)
     * via the confirmed `FUN_8c123e20` generic field-copy dispatcher
     * (this session's own "397-call-site unexamined utility" finding),
     * and returns the new entry's index, which this API pushes back to
     * the script as a handle. **The real purpose of this array is now
     * confirmed too**: `FUN_8c0988c0` iterates every registered pair
     * once per call, running each `(from, to)` segment through the
     * newly-found real collision-query engine (`FUN_8c11658c`, this
     * session's own "MAJOR" BSPT/GBSP-query finding) with a broad
     * `0xffc0` collision-category mask, and broadcasts ASB script event
     * `0x12` (with the pair's index as an argument) to every running
     * script whenever a query comes back positive. So `API[588]` is a
     * real scripted **"register a persistent line-of-sight/tripwire
     * sensor between 2 world points, get notified via event 0x12 when
     * something crosses/blocks it"** primitive — a genuinely new
     * gameplay-scripting mechanism, distinct from the passive
     * `.ACT`/BSP raycasts used elsewhere. Ground-truthed via
     * FUN_8c02a558/FUN_8c098864/FUN_8c0988c0/FUN_8c11658c. No such
     * sightline-sensor system exists on this port, so pop the 6 values
     * and push a 0 sentinel (previous stub already did this correctly
     * — label-only fix). */
    asb_pop_float(s); asb_pop_float(s); asb_pop_float(s);
    asb_pop_float(s); asb_pop_float(s); asb_pop_float(s);
    asb_push_int(s, 0);
}

static void api_589(asb_script_t *s)   /* [589] FUN_8c02a828  gladiator_bolt_sequence(mode, ...) */
{
    /* Completing a trace left "untraced": FUN_8c01c040 is a multi-mode
     * dispatcher (switch on the first popped int) for the "Gladiator"
     * boss's electrical bolt attack: mode 0 resets/arms the "Ps_Bolt_01"/
     * "Ps_Bolt_02" particle-system bolt effects and clears a "Bolt_FX"
     * flag on a target actor; mode 1 creates a UI widget via the confirmed
     * generic widget-creation call FUN_8c09934a named
     * "Aquadome_Gladiator_Bolt" (an Aquadome-level HUD indicator/warning
     * for the incoming bolt); mode 2 decrements a countdown with a
     * difficulty-dependent threshold (DAT_8c149f5c gates 0x32 vs 0x3c).
     * Ground-truthed via FUN_8c02a828/FUN_8c01c040. No boss-attack/HUD
     * system exists on this port, so pop the 3 values to keep the stack
     * balanced (previous stub popped nothing — same bug class as
     * API[397] etc.); behavior not implemented. */
    asb_pop_int(s);
    asb_pop_int(s);
    asb_pop_int(s);
}

static void api_590(asb_script_t *s)   /* [590] FUN_8c02a864  ramirez_spiders_director(sub_cmd, arg2, arg3) */
{
    /* DC: pops 3 ints and forwards to FUN_8c0b3f6c(arg3, sub_cmd, arg2) --
     * NOTE the callee's own C signature has a 4th (float) param this call
     * site never visibly supplies (same hidden-argument class documented
     * elsewhere in this project). FUN_8c0b3f6c is a mode-dispatch
     * "director" for the already-fully-mapped "Ramirez's Spiders"
     * mini-boss encounter (see todo.md's "Enemy AI navigation" -- err,
     * the spider-encounter API batch two rows up from the gadget-wheel
     * row -- for the spawn/reset/enable/engage/kill API surface,
     * DAT_8c25c108 4-slot array): sub_cmd 0 resolves/positions the
     * tracked boss object, checks the literal string "Boss_Flag" via
     * FUN_8c056848, switches to camera mode 0 via FUN_8c03550c(0) (see
     * todo.md's "Third-person follow camera" row's captured-camera-
     * sequence Follow-up), and sets up sound emitters; sub_cmd 1/3/4/5
     * are per-frame/phase-transition steps (sub_cmd 4 does a distance-
     * vs-threshold check that arms a phase timer); sub_cmd 6 ends the
     * encounter (clears the active flag); sub_cmd 7 is a boolean toggle;
     * sub_cmd 8 is a position getter. Ground-truthed via FUN_8c02a864/
     * FUN_8c0b3f6c. No mini-boss/spider subsystem exists on this port;
     * correct pop shape already, comment-only. */
    asb_pop_int(s);
    asb_pop_int(s);
    asb_pop_int(s);
}

static void api_591(asb_script_t *s)   /* [591] FUN_8c02a8a0  create_radio_message(track_name, a, b) */
{
    /* CONFIRMED 2026-07-31, "(tentative)" dropped -- and for once the
     * corpus corroborated a trace instead of overturning it. One
     * refinement: the popped ref is a subtitle-track **asset name**, not
     * literal display text as the note below says ("duplicates the text
     * itself"). It is the name handed to the .TXT subtitle allocator.
     *
     * Every one of the 12 call sites resolves, and resolves to that
     * script's *own* level directory -- checked against the files on
     * disk, not assumed:
     *
     *     ANGELA_F1_AS.ASB    Scene32_RL  -> assets/ANGELA_F1/LOCALE/<LANG>/SUBTITLE/SCENE32_RL.TXT
     *     LEILA_OFFICE.ASB    Scene20A_RL -> assets/LEILA_OFFICE/...
     *     LEILA_OFFICE.ASB    Scene20B_RL -> assets/LEILA_OFFICE/...
     *     S22_GS.ASB          Scene104_RL -> assets/S22_GS/...
     *     S23_MOVIE.ASB       Scene25_RL  -> assets/S23_MOVIE/...
     *     S31_FA.ASB          Scene27_RL  -> assets/S31_FA/...
     *     S36_FA.ASB          Scene29_RL  -> assets/S36_FA/...
     *     S37_39_MALL_GAR.ASB Scene302_RL -> assets/S37_39_MALL_GAR/...
     *     S41_46_BANK_AS.ASB  Scene37B_RL -> assets/S41_46_BANK/...
     *     S47_FA.ASB          Scene40A_RL -> assets/S47_FA/...
     *     S47_FA.ASB          Scene40B_RL -> assets/S47_FA/...
     *     S50_51_MOVIE.ASB    Scene42_RL  -> assets/S50_51_MOVIE/...
     *
     * **12 of 12, no mismatches, no missing files.** The `_RL` suffix is
     * the tell: "Radio Link", which independently explains the
     * `"Menu\RadioLinkBeep"` SFX the trace below found cached in the
     * very same function. A suffix on the script side and a literal in
     * the ROM agreeing on a name nobody chose to connect them.
     *
     * That also cross-confirms the .TXT subtitle system: these files sit
     * beside the cutscene subtitles under LOCALE/<LANG>/SUBTITLE/, so
     * radio dialogue is localized through the same pipeline, and the
     * `_RL` naming is what separates the two uses of it.
     *
     * The other two popped ints (record +0xc / +0x10) stay unidentified;
     * the corpus shows the first as an 0/1 flag and the second ranging
     * 12..67, plausibly a line count or an actor/voice id. Not claimed.
     *
     * Original trace, unchanged apart from the "text" -> "track name"
     * correction:
     *
     * DC: pops (int, int, ref=text), pushes a ref. MAJOR new finding: a
     * previously-uncatalogued "radio message" subsystem, tying together
     * 3 already-confirmed systems. FUN_8c0b38a4 allocates a 20-byte
     * record from the generic scratch arena (`FUN_8c09bf34`, whose
     * overflow guard prints the real verbatim string "ERROR: A
     * 'MemoryBlock' is too small!"), then (one-time lazy init, gated on
     * dedicated globals, independent of args): resolves and spawns 2
     * persistent off-world placeholder actors via the confirmed generic
     * object constructor `FUN_8c09934a` (API[14]'s target) using real
     * verbatim resource names `"VMSCALL\"+"VM_temp_angela"` and
     * `"VMSCALL\"+"VM_temp_hawke"`, registering both into the confirmed
     * global object array (`&DAT_8c270df8`); also caches a "radio link
     * beep" SFX id via the confirmed menu-SFX resolver `FUN_8c02c58e`
     * (real string "Menu\RadioLinkBeep") -- no reader of that cached id
     * was found within this trace's radius, so its actual play-trigger
     * site is unconfirmed. Then allocates a subtitle-track head node for
     * the popped text via the confirmed `.TXT` subtitle-track allocator
     * `FUN_8c0e3d6c` (API[597]'s target) into `record+4`, duplicates the
     * text itself into `record+8` via the confirmed strcpy helper
     * (API[418]'s target), and stores the other 2 popped ints at
     * `record+0xc`/`+0x10`. Pushes the record pointer. Reads as
     * "queue a one-shot radio message" -- creates the subtitle+text
     * payload and lazily ensures the Angela/Hawke placeholder speaker
     * actors exist; `API[592]` below is the play/consume counterpart.
     * 12 real corpus call sites, e.g. ANGELA_F1_AS.ASB. Ground-truthed
     * via FUN_8c02a8a0/FUN_8c0b38a4/FUN_8c09bf34/FUN_8c09934a/
     * FUN_8c0e3d6c/FUN_8c02c58e. No such radio-message system exists on
     * this port, so the existing pop/push shape is already correct
     * (label-only fix). */
    asb_pop_int(s);
    asb_pop_int(s);
    asb_pop_ref(s);
    asb_push_ref(s, NULL);
}

static void api_592(asb_script_t *s)   /* [592] play_radio_message (tentative) — FUN_8c02a8ec -> FUN_8c0b3a68 */
{
    /* DC: pops 1 int (the record handle API[591] above returns),
     * forwards to FUN_8c0b3a68, the play/consume counterpart:
     * `FUN_8c0b3ca4(record+8)` (the message's duplicated text pointer)
     * hardcodes **channel index 3** of the same confirmed ADX-streaming
     * `handle_table`/`0x8c18af28` cluster this session already ground-
     * truthed for `API[364]` above — (re)prepares that channel and sets
     * its volume to 1.0, strongly suggesting channel 3 of the 4-slot
     * table is a reserved "voice/dialogue" channel, distinct from
     * channels 0-2. Then releases the record's subtitle-track node via
     * the confirmed free routine `FUN_8c0e3dc8` (API[598]'s target), and
     * runs on-screen text/HUD presentation setup (a fixed font handle,
     * position/scale from the confirmed per-frame delta-time globals,
     * a fixed color) followed by a confirmed 30-frame timed-effect
     * trigger (`FUN_8c073870(0x1e)`). Reads as "display this radio
     * message's subtitle text for ~30 frames while starting ADX voice
     * playback on the dedicated channel" -- a scripted "radio chatter"
     * feature. Which of the 2 lazily-spawned Angela/Hawke actors
     * "speaks" for a given call wasn't determined within this trace's
     * radius. 12 real corpus call sites, e.g. ANGELA_F1_AS.ASB. Ground-
     * truthed via FUN_8c02a8ec/FUN_8c0b3a68/FUN_8c0b3ca4/FUN_8c0e3dc8;
     * see API[591] above for the create half and API[364] for the
     * shared ADX-channel cluster. No such system exists on this port,
     * so pop the value to keep the stack balanced (previous stub
     * already did this correctly — label-only fix). */
    asb_pop_int(s);
}

static void api_593(asb_script_t *s)   /* [593] init_title_screen -- was mislabeled "trigger_op" (was already the right function, just not fully traced) */
{
    /* NOT a generic "trigger_op" -- ground-truthed via FUN_8c0f0050's full
     * body: allocates a 0x13c-byte state struct and populates a **13-slot
     * function-pointer dispatch table** at fixed offsets (0x48-0x80,
     * LAB_8c0ed47c..LAB_8c0ef264) -- the top-level title-screen/attract-
     * mode state machine. It resolves the resource name literal
     * `"Scene01_06"` (the string this API slot was originally flagged
     * for, in an earlier pass, as "no smoking-gun string" -- it just
     * hadn't been read this deep yet) as the title screen's associated
     * scene, and unconditionally calls FUN_8c0ef320, which loads the
     * **Headhunter logo widget in all 5 supported languages**
     * ("logo_headhunter"/"_german"/"_french"/"_spanish"/"_italian",
     * selected later via the confirmed `DAT_8c152470` language global) --
     * unambiguous confirmation this is the title/attract-mode screen.
     * Takes no VM operand, forwards the calling script's own pointer,
     * confirmed zero pop/push-helper calls anywhere in its body.
     * Ground-truthed via FUN_8c02a90a -> FUN_8c0f0050 -> FUN_8c0ef320.
     * Fixed a real over-pop bug: the previous stub popped 1 int the real
     * function never consumes — same class as the
     * API[560]/[446]/[476]/[535]/[543] over-pop fixes above. No title-
     * screen system exists on this port, so this stays a no-op. */
    (void)s;
}

static void api_594(asb_script_t *s)   /* [594] tick_title_screen — FUN_8c02a92c -> FUN_8c0f06f8 */
{
    /* DC: takes no VM operand — forwards the calling script's own pointer
     * into FUN_8c0f06f8, which operates directly on `DAT_8c151e84` — the
     * exact 0x13c-byte state struct API[593]/init_title_screen allocates
     * and populates a 13-slot dispatch table for. This is that state
     * machine's **per-frame tick**: dispatches to the current state's
     * handler via the function-pointer table at `+0x88*4 + struct + 0x48`
     * (indexed by the confirmed state field written by init), advances a
     * rotating-logo animation angle (`+0x14`, wrapped at 2π), re-selects
     * the language-specific logo widget each frame
     * (`*(&DAT_8c2dfd60 + DAT_8c152470*4)`, the exact same array
     * FUN_8c0ef320/init built), and runs a fade-transition countdown
     * (`+0x2c`) between states, including a branch at state `5` that
     * checks an idle/AFK timer (`DAT_8c147b30 - struct+0x40 > 0x2c`) and
     * a confirmed-elsewhere function `FUN_8c09ec68`, transitioning into
     * an alert/attract-mode state via `FUN_8c09f010` on timeout. Always
     * returns 1. No title-screen system exists on this port, so this
     * stays a no-op. Ground-truthed via FUN_8c02a92c -> FUN_8c0f06f8
     * (todo.md's "Block 2 deep pass, batch 29" find, resolved further
     * this session). Correct empty shape already. */
    (void)s;
}

static void api_595(asb_script_t *s)   /* [595] set_database_document_unlocked(doc_id, unlocked) — FUN_8c02a944 -> FUN_8c11b82c */
{
    /* CORRECTED 2026-08-10 alongside `API[301]` — see that comment for the
     * full ground truth. This is the general set/clear form of the same
     * document-unlock write: `unlocked` is a real popped value rather than
     * a fixed `1`, so it can also re-lock a document (clears flag bit 1
     * and the persistent bank-`0x87` bit, skipping the list-rebuild and
     * row-position side effects).
     *
     * This API is what settled the correction. Its **58 call sites are
     * every one of them in `LEILA_OFFICE.ASB`**, with arguments 1, 2, 3 …
     * 58 in an unbroken run and `unlocked = 1` throughout — records 2..59,
     * i.e. the entire document table bar record 0. A waypoint graph is not
     * populated by 58 consecutive integer literals in a single script;
     * a "reveal every entry" pass over a fixed 60-record table is.
     *
     * No database screen exists on this port, so pop both values. */
    asb_pop_int(s);
    asb_pop_int(s);
}

static void api_596(asb_script_t *s)   /* [596] FUN_8c02a974  show_insert_disc2_prompt */
{
    /* DC: takes no VM operand at all — directly writes `DAT_8c15174c =
     * 2` — not just "adjacent to" but the EXACT same global `API[561]`/
     * `detect_current_disc` sets from its own disc-scan loop. This API
     * skips the scan entirely and force-sets the "current disc" state
     * to disc 2. Also zeroes/sets several sibling globals and copies a
     * config-like struct pair (`_DAT_8c2cf058`/`_DAT_8c2cf05c` from
     * `_DAT_8c248364`/`74`/`78`) before calling 2 further functions with
     * the calling script's own pointer. Sole real corpus caller
     * `S65_MOVIE.ASB` (a late-game cutscene script) is consistent with
     * "this movie is disc-2 content, force the disc-2 state/prompt a
     * swap" rather than waiting for the passive per-frame scan.
     * Ground-truthed via FUN_8c02a974/FUN_8c029f40 (cross-referenced
     * against `API[561]`'s own writeup).
     *
     * 2026-08-09, the two "untraced utility functions" resolved — this
     * API does not merely set a flag, it PUTS THE PROMPT ON SCREEN:
     *   - FUN_8c123e20 is not untraced; it is the documented 17-entry
     *     jump table into one shared fallthrough chain.
     *   - FUN_8c083534 builds the "INSERT DISC 2" screen: two text lines
     *     via FUN_8c0e9e74(Font_menu, x=0x208, y=0x2f and 0x3e, white,
     *     width 0x168), then DAT_8c14da20 = 2 (screen index) and
     *     DAT_8c14b730 = 1. Confirmed against the shipped localization:
     *     STRING_COLLECTION.CSV carries exactly one two-line disc-swap
     *     body ("and change the disc. After replacing Disc 1" / "with
     *     Disc 2, close the disc door.") under an "INSERT DISC 2"
     *     heading -- two strings, two draw calls.
     * FUN_8c0866a4 drives that screen; on confirm it sets DAT_8c15174c
     * = 2 and, 20 frames later, requests scene "MainMenu" -- so the
     * handover returns to the main menu rather than loading a level.
     * Still no disc-swap/level-transition state on this port, so the
     * empty shape stays correct. */
    (void)s;
}

/* ------------------------------------------------------------------ */
/* Subtitle-track pool -- API[597] / API[598]                           */
/* ------------------------------------------------------------------ */
/* The DC allocates every node out of an arena (DAT_8c24a50c) and never frees
 * a track at all -- FUN_8c0e3dc8, which this project previously labeled the
 * "free/release counterpart", does nothing of the kind (see api_598). This
 * pool therefore reuses a slot per name rather than growing without bound,
 * and releases everything on a level change. */
#define ASB_MAX_SUBTITLE_TRACKS 16

static struct {
    char             name[64];
    TxtSubtitleTrack track;
    int              loaded;
} g_asb_sub_tracks[ASB_MAX_SUBTITLE_TRACKS];
static int g_asb_sub_track_count = 0;

/* The DC's 5-entry language table, &PTR_s_Locale_English at 0x8c152474,
 * indexed by DAT_8c152470 -- the same index this port keeps in
 * g_config.language. Order is fixed by the ROM, not by preference. */
static const char *k_asb_lang_dir[5] = {
    "ENGLISH", "GERMAN", "FRENCH", "SPANISH", "ITALIAN"
};

/* Resolves and parses `<archive>\LOCALE\<LANG>\SubTitle\<name>.txt`, archive
 * first and then the extracted tree -- the same two-source order locale.c
 * uses, and for the same reason: the shared archives are not the one open
 * during a level. Falls back to English when the configured language has no
 * file, which is what the shipped Italian set needs (93 files across 3
 * archives, against 177 across 37 for the other four). */
static int subtitle_resolve_and_load(const char *name, TxtSubtitleTrack *out)
{
    if (!name || !*name) return 0;

    /* The script may pass a DC-style path; keep the basename without .txt. */
    char leaf[128];
    snprintf(leaf, sizeof(leaf), "%s", name);
    for (char *p = leaf; *p; p++) if (*p == '\\') *p = '/';
    char *slash = strrchr(leaf, '/');
    if (slash) memmove(leaf, slash + 1, strlen(slash + 1) + 1);
    size_t ll = strlen(leaf);
    if (ll > 4 && strcasecmp(leaf + ll - 4, ".txt") == 0) leaf[ll - 4] = '\0';
    if (!*leaf) return 0;

    /* The API wrapper FUN_8c02a9ec prepends "Scene" (format string
     * s_Scene_s_8c1330dc) before FUN_8c0e38a4 ever sees the name, so the
     * script argument `18` means the file `Scene18.txt` and
     * `Angelas_CutX_Book` means `SceneAngelas_CutX_Book.txt`. Without this
     * every single corpus name misses -- which is exactly how it was found,
     * on the first headless run against ANGELA_F1. Names that already carry
     * the prefix are left alone so a direct caller still works. */
    char stem[160];
    if (strncasecmp(leaf, "Scene", 5) == 0)
        snprintf(stem, sizeof(stem), "%s", leaf);
    else
        snprintf(stem, sizeof(stem), "Scene%s", leaf);

    int lang = g_config.language;
    if (lang < 0 || lang > 4) lang = 0;

    for (int attempt = 0; attempt < 2; attempt++) {
        const char *dir = k_asb_lang_dir[attempt == 0 ? lang : 0];

        char want[192];
        snprintf(want, sizeof(want), "\\%s\\SUBTITLE\\%s.TXT", dir, stem);
        int wlen = (int)strlen(want);
        int n = game_ahf_entry_count();
        for (int i = 0; i < n; i++) {
            const char *p = game_ahf_entry_path(i);
            if (!p) continue;
            int plen = (int)strlen(p);
            if (plen < wlen || strcasecmp(p + plen - wlen, want) != 0) continue;
            if (!game_ahf_find_entry(p)) continue;
            const char *data = (const char *)game_ahf_entry_data();
            int          len = game_ahf_entry_size();
            if (data && len > 0 && txt_subtitle_parse(out, data, (size_t)len))
                return 1;
        }

        const char *ahf_name = game_ahf_get_name();
        char level[128] = "";
        if (ahf_name && *ahf_name) {
            const char *base = ahf_name;
            if (strncasecmp(base, "AHFDATA_", 8) == 0 ||
                strncasecmp(base, "AHFData_", 8) == 0) base += 8;
            snprintf(level, sizeof(level), "%s", base);
            size_t bl = strlen(level);
            if (bl > 4 && strcasecmp(level + bl - 4, ".AHF") == 0) level[bl - 4] = '\0';
        }
        if (!*level) continue;

        for (int d = 0; d < paths_asset_root_count(); d++) {
            char path[512];
            snprintf(path, sizeof(path), "%s/%s/%s/%s/SUBTITLE/%s.TXT",
                     paths_asset_root(d), level, paths_locale_subdir(), dir, stem);
            if (txt_subtitle_parse_file(out, path)) return 1;
        }

        if (lang == 0) break;   /* the fallback would repeat the same attempt */
    }
    return 0;
}

/* Frees every loaded track. Called on level change alongside the other
 * per-level pools. */
void asb_subtitle_tracks_reset(void)
{
    ui_text_stop_subtitle_track();
    for (int i = 0; i < g_asb_sub_track_count; i++)
        if (g_asb_sub_tracks[i].loaded)
            txt_subtitle_free(&g_asb_sub_tracks[i].track);
    memset(g_asb_sub_tracks, 0, sizeof(g_asb_sub_tracks));
    g_asb_sub_track_count = 0;
}

static void api_597(asb_script_t *s)   /* [597] FUN_8c02a9ec  load_scene_subtitle_track */
{
    /* DC: pops 1 ref (scene/cutscene name), builds a path via a real
     * recovered format string (`"%s%sSubTitle\%s.txt"`-shaped,
     * `s__s_sSubTitle__s_txt`) combining the generic asset root, the
     * confirmed language-name table (`&PTR_s_Locale_English`, indexed
     * by `DAT_8c152470`), and the popped name, then loads and parses
     * it -- a genuinely new, previously-undocumented **plain-text
     * subtitle-track format**, confirmed against real files:
     * `assets/<scene>/LOCALE/<LANG>/SUBTITLE/<name>.TXT`, e.g.
     * `assets/S22_GS/LOCALE/ENGLISH/SUBTITLE/SCENEGAS_CUT03.TXT` --
     * `GAS_CUT03` matching this project's already-confirmed `.ACM`
     * cutscene of the same name, i.e. this is the real subtitle track
     * synced to that cutscene's playback. **Format, read directly off
     * a real file**: `;MM:SS;text` entries (timestamp parsed as
     * `minutes*60+seconds`, scaled `*0x3c`), where `text` can span
     * multiple physical lines (each `\n` appends to the same timed
     * entry, closing and starting a fresh output node via
     * `FUN_8c0e3808`/`FUN_8c0e37bc`), plus a `{a,b,...}` bracket syntax
     * for inline numeric parameters (not fully decoded this pass --
     * plausibly per-line duration/position/style overrides). Builds a
     * linked list of parsed entries (`FUN_8c0e3d6c` allocates the
     * 0x18-byte head node) and returns a handle. 44 real corpus call
     * sites across 20 scripts. Ground-truthed via FUN_8c02a9ec/
     * FUN_8c0e3d6c/FUN_8c0e38a4. Full spec (timestamp scaling, the
     * `{...}` syntax, and the linked-node layout) not yet written up
     * in `docs/formats.md` beyond this comment -- see `todo.md`'s new
     * row for the summary.
     *
     * IMPLEMENTED (todo.md (257)). `src/txt_loader.c` now parses the
     * format, and this handler resolves the file the same way the DC
     * builds its path -- current archive first, then the extracted
     * tree, with the language directory taken from the same 5-entry
     * table. The returned handle is a 1-based pool index; 0 still
     * means "no track", exactly as before, so a missing file degrades
     * to the old behaviour instead of failing.
     *
     * TWO CORRECTIONS to the text above, both from the parser itself:
     * the timestamp is PLAIN SECONDS (`*0x3c` converts minutes, there
     * is no frame-rate scaling), and the `{a,b,...}` bracket is an RGB
     * COLOUR, not "per-line duration/position/style overrides". There
     * is also a FOURTH directive that comment never mentioned,
     * `#"name"`, which switches the FONT mid-track. See
     * `src/txt_loader.h`. */
    const char *name = asb_pop_str(s);
    if (!name || !*name) { asb_push_int(s, 0); return; }

    for (int i = 0; i < g_asb_sub_track_count; i++)
        if (strcasecmp(g_asb_sub_tracks[i].name, name) == 0) {
            asb_push_int(s, g_asb_sub_tracks[i].loaded ? i + 1 : 0);
            return;
        }

    if (g_asb_sub_track_count >= ASB_MAX_SUBTITLE_TRACKS) {
        fprintf(stderr, "[asb] load_scene_subtitle_track: pool full, '%s' dropped\n", name);
        asb_push_int(s, 0);
        return;
    }

    int idx = g_asb_sub_track_count++;
    snprintf(g_asb_sub_tracks[idx].name, sizeof(g_asb_sub_tracks[idx].name), "%s", name);
    g_asb_sub_tracks[idx].loaded =
        subtitle_resolve_and_load(name, &g_asb_sub_tracks[idx].track);

    if (!g_asb_sub_tracks[idx].loaded) {
        fprintf(stderr, "[asb] load_scene_subtitle_track: no .TXT for '%s'\n", name);
        asb_push_int(s, 0);
        return;
    }

    const TxtSubtitleTrack *t = &g_asb_sub_tracks[idx].track;
    int timed = 0, last = 0;
    for (int i = 0; i < t->count; i++)
        if (t->cues[i].time > 0) { timed++; if (t->cues[i].time > last) last = t->cues[i].time; }
    fprintf(stderr, "[asb] subtitle_track[%d] '%s' cues=%d timed=%d length=%ds\n",
            idx, name, t->count, timed, last);
    asb_push_int(s, idx + 1);
}

static void api_598(asb_script_t *s)   /* [598] FUN_8c02aa38  set_active_subtitle_track */
{
    /* CORRECTED (todo.md (257)). This was labeled
     * `free_scene_subtitle_track`, described as "the confirmed
     * free/release counterpart" -- and the comment itself admitted the
     * target was "not read in full, inferred from address adjacency +
     * naming symmetry". Reading it settles the question the other way.
     * FUN_8c0e3dc8 is two instructions:
     *
     *     DAT_8c151e10 = param_1;   return;
     *
     * It frees nothing. It STORES the handle into the module's active-
     * track global -- the very one FUN_8c0e4006 reads every frame to
     * decide what to draw, and the one FUN_8c0e3d6c deliberately
     * clears back to 0 after parsing. So API[598] ACTIVATES a track
     * that API[597] loaded. Nothing in the module ever frees a node:
     * they come from the arena allocator at DAT_8c24a50c and go away
     * with it.
     *
     * The 44/42 call-site split that read as "a load+free pairing"
     * reads just as well as load-then-activate, so it never was
     * evidence either way.
     *
     * Real playback start is a third function, FUN_8c0e3dd8, which
     * samples the timer into _DAT_8c2d345c, raises DAT_8c151e14 and
     * resets the sticky font/colour to Font_Big/white. The only caller
     * chain that reaches it is the radio-link/videophone conversation
     * setup (FUN_8c0b38a4 builds a 0x14 record holding the track, the
     * `Menu_RadioLinkBeep` cue and the `VM_temp_angela`/`VM_temp_hawke`
     * head models; FUN_8c0b3a68 starts it). This port folds activation
     * and start together because no API in the 619-entry table exposes
     * them separately. */
    int handle = asb_pop_int(s);
    if (handle <= 0 || handle > g_asb_sub_track_count ||
        !g_asb_sub_tracks[handle - 1].loaded) {
        ui_text_stop_subtitle_track();
        return;
    }
    ui_text_play_subtitle_track(&g_asb_sub_tracks[handle - 1].track);
}

static void api_599(asb_script_t *s)   /* [599] FUN_8c02aa54  set_mission_flag */
{
    asb_pop_int(s);
}

static void api_600(asb_script_t *s)   /* [600] FUN_8c02ab18  init_leila_hints */
{
    /* DC: takes no VM operand — forwards the calling script's own
     * pointer into FUN_8c094660, which sets DAT_8c150e58=1 and loops 6
     * times loading LEILA_HELP_<N>.TXT (indices 0-5) via FUN_8c094454 --
     * a real localized text-file loader: builds
     * "...LEILA_HELP_<lang><N>", resolved through the same language
     * global (DAT_8c152470) as the CSV localization system, reads up to
     * 8KB and splits it on newlines into up to 3 separately-stored
     * display lines per hint. **2026-07-17: found the real trigger this
     * feeds** -- FUN_8c04ceac (the confirmed real Start-button handler,
     * see the Pause Menu row) checks DAT_8c150e58 right where it would
     * normally open the pause menu: if the hints are active, pressing
     * Start shows a message box (FUN_8c094700/show_menu_message_box)
     * instead of the pause menu. So `init_leila_hints` doesn't just
     * preload text -- it repurposes the Start button into a
     * "show contextual help" button for as long as the hints stay
     * active, tied to a named character "Leila" (plausibly an AI-
     * headset companion/tutorial-voice character, matching the
     * LEILA_OFFICE level). Ground-truthed via FUN_8c02ab18 (todo.md's
     * "Block 2 deep pass, batch 2" find, extended in the "Pause menu"
     * row's Leila-hints Follow-up). No hint-text/subtitle system exists
     * on this port, so there's nothing to load — correct empty shape
     * already. */
    (void)s;
}

static void api_601(asb_script_t *s)   /* [601] FUN_8c02ab2c  NOT anim-related — see below */
{
    /* Previously flagged as an unresolved "anim-play" candidate. Ground truth:
     * FUN_8c02ab2c pops one int and calls FUN_8c0946ec(v), which is just
     * `DAT_8c150e54 = v` — a single global int store, nothing else. Its only
     * reader found so far, FUN_8c0948d2, uses it as `DAT_8c150e54 * 0xc +
     * DAT_8c150e50` to index a table of values fed straight into HUD/menu font
     * draw calls (s_Font_Options_Small / s_Font_menu) — i.e. this sets a
     * menu/HUD colour-or-string-set index, not an animation or gameplay state.
     * Nothing to wire to object.c; leave as a plain store once a menu system
     * exists to consume it. */
    asb_pop_int(s);
}

static void api_602(asb_script_t *s)   /* [602] show_menu_message_box — FUN_8c02ab54 -> FUN_8c094700 */
{
    /* DC: takes no VM operand — forwards the calling script's own pointer
     * into FUN_8c094700, which: saves the current scene-transition state
     * (via the confirmed FUN_8c073980 getter, same pattern as the
     * API[477] enter/exit trio) into DAT_8c150e5c, sets a 10-frame
     * minimum-display counter (`_DAT_8c2d345c = 10`), registers
     * FUN_8c0948d2 as a per-frame callback (`FUN_8c073eba(0x207, ...)`),
     * and shows HUD indicator `0x6d` at a fixed screen position via the
     * confirmed indicator system (`FUN_8c0822cc`, todo.md batch 6). The
     * registered callback (FUN_8c0948d2) draws a menu-style message box
     * using `s_Font_Options_Small`/`s_Font_menu`, indexed by
     * `DAT_8c150e54` — the exact same "menu message index" API[601]
     * above sets — and, once the 10-frame counter elapses, dismisses
     * itself on any of 3 button-press states via FUN_8c094758 (which
     * restores the saved transition state and hides indicator `0x6d` —
     * the confirmed exact inverse of this call). Reads as a generic
     * **"show the currently-selected menu message/dialog box"** call
     * (candidates seen nearby: "ContinueMenu"), paired with API[601]
     * setting which message to show. Ground-truthed via FUN_8c02ab54 ->
     * FUN_8c094700 -> FUN_8c0948d2/FUN_8c094758 (todo.md's "Block 2 deep
     * pass, batch 29" find, resolved further this session). No menu
     * system exists on this port, so this stays a no-op — correct empty
     * shape already. */
    (void)s;
}

static void api_603(asb_script_t *s)   /* [603] FUN_8c02ab68  init_end_picture_menu -- was mislabeled "level_load_op" */
{
    /* NOT a level-load op -- ground-truthed via FUN_8c07209c (the real
     * body FUN_8c02ab68 forwards into): allocates a small record, creates
     * one UI widget via the confirmed generic widget-creation call
     * FUN_8c09934a (same one used by API[14]/[444]/[476] above) named via
     * FUN_8c0a1914(s_menu_, s_end_picture_) -- i.e. sets up the
     * end-of-level/"end picture" results-screen menu widget, not level
     * asset loading. Takes no VM operand, forwards the calling script's
     * own pointer. No menu/HUD widget system exists on this port, so this
     * stays a no-op. */
    (void)s;
}

static void api_604(asb_script_t *s)   /* [604] FUN_8c02aa7c  attach_to_locator_pool_a(name, obj) -- 16-slot named-locator registry */
{
    /* DC: pops 1 ref then 1 int, forwards to FUN_8c061d7e — now traced:
     * resolves a named-sub-object index (`FUN_8c0ca314`, a linear
     * string-compare scan) on the object at the confirmed live-enemy
     * table's own `+0x1c` object-handle field (`DAT_8c14b0bc+0x1c` —
     * the same enemy-record field `API[26]`'s writeup already
     * ground-truthed), then registers `(popped_ref, resolved_index)`
     * as a new entry in a growable table (`_DAT_8c235678` counter).
     * `API[605]`/`[606]` below are byte-identical siblings registering
     * into 2 SEPARATE parallel tables instead — 3 independent named-
     * lookup registries keyed off the same enemy-relative name
     * resolver. **RECONCILED with `API[575]`**: the scanned sub-list
     * (`handle+0x188`, `0xa4`-byte stride) is a genuinely generic
     * "N attached sub-components" pointer field this engine reuses
     * per object type — bike objects use it for wheel physics
     * (`API[410]`/`[411]`), the player object for 9 contact points
     * (`API[575]`), and here an enemy object for named sub-slot lookup
     * (this record's own `+0x9c` field is itself a pointer whose
     * `+0x134` holds the name string `FUN_8c0dd3a4` compares against)
     * — not a coincidence, confirmed intentional code reuse of one
     * generic slot mechanism. Ground-truthed via FUN_8c02aa7c/
     * FUN_8c061d7e/FUN_8c0ca314 (cross-referenced against `API[575]`'s
     * and `API[410]`'s own writeups). No such registry exists on this
     * port, so pop the 2 values (previous stub already did this
     * correctly — label-only fix).
     *
     * **RESOLVED 2026-08-02 (todo.md entry 37): these attach objects
     * to named LOCATORS on the boss model, and the a/b/c split is by
     * attachment transform, not three unrelated "lookups".** The
     * writeup above was right about the mechanism and could not be
     * right about the purpose, because until entry (36) made disc 2
     * readable this family had **zero visible call sites** — every one
     * of them lives in `SXX_LAB_DOME_BOSS`, the Adam final-boss level.
     *
     * Two new pieces of evidence:
     *
     * 1. The consumer. `FUN_8c06176c` walks all three tables every
     *    frame; per entry it skips unless a flag byte at `entry+3` is
     *    set, indexes the owning model's `handle+0x188` sub-record
     *    array by the stored resolved index (`* 0xa4`), builds a
     *    matrix from the entry object's own position/rotation
     *    (`obj+8` / `obj+0x50`), multiplies in a **per-table constant**
     *    (`_DAT_8c061924` for A, `_DAT_8c061a54` for B, a third for C
     *    — these are float-pool loads, which Ghidra renders as a bogus
     *    `CONCAT44` of the callee's own pool address; disassemble to
     *    read them), composes with the bone's world matrix and writes
     *    the result back. That is a parent-to-bone transform with a
     *    fixed per-pool offset — three pools because three attachment
     *    conventions, not three registries.
     *
     * 2. The corpus. `tools/api_string_args.py` on the widened corpus:
     *      A: Loc_Armor_Body, _LeftShinBone, _LeftShoulder,
     *         _RightShinBone, _RightShoulder
     *      B: Loc_Armor_LeftThigh, _RightThigh
     *      C: Loc_Armor_Helmet
     *    All 8 `Loc_Armor_*` names occur exactly once in `ADAM2.AOB`,
     *    and checking *where* corrects a guess worth recording: each
     *    is an `OBJ_` sub-object of type `3D_Spark` carrying a `NAME`
     *    tag — an effect locator, **not** a skeleton bone. That fits
     *    the resolver the writeup above already traced (it scans the
     *    `handle+0x188` sub-object list, whose records name themselves
     *    at `+0x9c → +0x134`), and it is why the first draft of this
     *    note calling them "bones" was wrong: this port's AOB parser
     *    surfaces none of the 47 nodes with a name, so the names had
     *    to come from somewhere else.
     *
     *    Each piece has its own script (`ADAM_ARMOR_BODY.ASB`,
     *    `ADAM_HELMET.ASB`, …, 8 of them + `ADAM_ARMOR.ASB`). The
     *    matching `Armor_*` names — same list, no `Loc_` prefix — go
     *    to `API[39]`/`set_submeshes_visible_by_tag`, confirming that
     *    label at the same time; `ADAM2.AOB` really does carry
     *    `Armor_Body` / `Armor_LeftShoulder` / `Armor_RightShoulder`
     *    as named objects. So: destructible armour — a `3D_Spark`
     *    locator marks where each piece sits, a script instance owns
     *    it, and the submesh is hidden when the piece is destroyed.
     *
     * Capacities, from the contiguous global layout (every boundary
     * cross-checks against the next table's counter):
     *      A  count 0x8c235678, arrays 0x8c23567c / 0x8c2356bc  → 16
     *      B  count 0x8c2356fc, arrays 0x8c235700 / 0x8c235710  →  4
     *      C  count 0x8c235720, arrays 0x8c235724 / 0x8c23572c  →  2
     * The corpus uses 5 / 2 / 1 of those — consistent, no overflow.
     *
     * Still popping only: this port has bone tables (`aob_loader.c`)
     * but no concept of one object parented to another object's named
     * sub-object, so there is nowhere to put the effect yet. See
     * todo.md (37). */
    asb_pop_ref(s);
    asb_pop_int(s);
}

static void api_605(asb_script_t *s)   /* [605] FUN_8c02aab0  attach_to_locator_pool_b(name, obj) -- 4-slot, thigh armour */
{
    /* DC: byte-identical shape to API[604] above except it forwards to
     * the sibling FUN_8c061ddc, registering into a separate parallel
     * table (`_DAT_8c2356fc` counter) — see API[604]'s comment for the
     * full 3-way family writeup. Ground-truthed via FUN_8c02aab0/
     * FUN_8c061ddc. Pop the 2 values (previous stub already did this
     * correctly — label-only fix). */
    asb_pop_ref(s);
    asb_pop_int(s);
}

static void api_606(asb_script_t *s)   /* [606] FUN_8c02aae4  attach_to_locator_pool_c(name, obj) -- 2-slot, helmet */
{
    /* DC: byte-identical shape to API[604]/[605] above except it
     * forwards to the sibling FUN_8c061e2c, registering into a 3rd
     * parallel table (`_DAT_8c235720` counter) — see API[604]'s
     * comment for the full 3-way family writeup. Ground-truthed via
     * FUN_8c02aae4/FUN_8c061e2c. Pop the 2 values (previous stub
     * already did this correctly — label-only fix). */
    asb_pop_ref(s);
    asb_pop_int(s);
}

static void api_607(asb_script_t *s)   /* [607] FUN_8c02ac14  set_hud_notification_color (tentative) */
{
    /* DC: pops 4 floats and forwards to FUN_8c09ef00 -- confirmed part
     * of the same HUD-notification system `API[609]`/
     * `show_hud_notification` above operates on (identical globals,
     * `0x8c24dxxx` region: `_DAT_8c24d854`/`858`/`85c`/`860`/`864`
     * here vs. `_DAT_8c24d7cc`-`878` there -- same data area, different
     * fields). Runs each popped float through `FUN_8c09ecb8(0,
     * 0x3f800000, &value)` -- a clamp/interpolate-toward-`1.0` utility
     * -- then stores the 4 results into fixed globals. 4 floats
     * clamped into a `0.0`-`1.0`-ish range reads as **RGBA color
     * components** -- plausibly "set the color of the next HUD
     * notification," complementing `API[609]`'s message/template
     * selection. 69 real corpus call sites across 65 scripts. Ground-
     * truthed via FUN_8c02ac14/FUN_8c09ef00/FUN_8c09ecb8 (partial);
     * see API[609] above for the shared HUD-notification system
     * writeup. No such HUD-notification system exists on this port,
     * so pop shape was already correct (label-only fix). */
    asb_pop_float(s);
    asb_pop_float(s);
    asb_pop_float(s);
    asb_pop_float(s);
}

static void api_608(asb_script_t *s)   /* [608] FUN_8c02ac64  set_hud_notification_scale (tentative) */
{
    /* DC: pops 1 float, conditionally forwards to FUN_8c09fe54 — now
     * traced: stores the value into `_DAT_8c24d850`, the field
     * IMMEDIATELY preceding `API[607]`'s own confirmed RGBA-color
     * quartet (`_DAT_8c24d854`-`864`) in the same struct — i.e. this is
     * the SAME `show_hud_notification` (`API[609]`) system, one field
     * earlier than the color block. A single float sitting right before
     * an RGBA color is plausibly a scale/size or duration parameter for
     * the HUD-notification message. Ground-truthed via FUN_8c02ac64/
     * FUN_8c09fe54 (cross-referenced against `API[607]`'s field-offset
     * writeup). No such HUD-notification system exists on this port,
     * so pop the value (previous stub already did this correctly —
     * label-only fix). */
    asb_pop_float(s);
}

static void api_609(asb_script_t *s)   /* [609] FUN_8c02abd4  play_music_track -- was mislabeled "show_hud_notification" */
{
    /* DC: pops (int, int, name_ref) and forwards to FUN_8c09f010 -- a
     * substantial (150+ line) function resetting a 3-slot HUD-message
     * template system (`FUN_8c02e45c(0)`/`(1)`/`(2)`, plus several
     * `_DAT_8c24d7xx` state fields), optionally copying the popped
     * name into a fixed buffer (`0x8c24d7e0`) and randomly picking one
     * of 2 sub-variants via the confirmed RNG (`FUN_8c0b6cc4(0,1)`,
     * `API[48]`/`random_int`). One conditional branch (gated on the
     * 2nd popped int) explicitly sets message-slot `2`'s template to
     * the real recovered string **`"AlertModePercGML"`** via
     * `FUN_8c02e41c(2, name)` -- reads as "this slot shows an alert-
     * level percentage indicator" (`GML` plausibly a UI-template
     * naming suffix, matching other `Font_*`-style asset names this
     * project has already found), tying this call into the game's
     * broader enemy-detection/alert system (already extensively
     * ground-truthed elsewhere in this doc). Overall behavior reads as
     * "configure and show a HUD notification/message, optionally an
     * alert-percentage variant" but the full field-by-field logic
     * (the `FUN_8c09ed38`/`FUN_8c02e488` scaling math, what the other
     * 2 message slots show) wasn't traced to completion this pass --
     * labeled tentative. 91 real corpus call sites across 67 scripts.
     * Ground-truthed via FUN_8c02abd4/FUN_8c09f010 (partial). No such
     * HUD-notification system exists on this port, so pop the 3
     * values to keep the stack balanced (previous stub already did
     * this correctly -- label-only fix).
     *
     * **CORRECTED 2026-07-31 (todo.md entry 23): this is MUSIC, not a
     * HUD notification.** Found with the new `tools/api_string_args.py`,
     * which resolves what scripts actually name at each call site.
     * **100% of the 63 resolvable name arguments end in `GML`** --
     * `JackWalkGML` (13), `LEILA2GML` (8), `JacksThemeGML` (8),
     * `JacksThemeEdit1GML` (7), `LEILA3GML`, `LEILA1GML` -- which are
     * the game's music-track names, not UI templates.
     *
     * The guess above that "GML plausibly is a UI-template naming
     * suffix" is exactly what went wrong: `AlertModePercGML` was read
     * as a HUD string because it was the only such name visible from
     * the ROM side. There are only 3 `*GML` strings in the entire ROM
     * (`AlertModeLongGML`, `AlertModeShortGML`, `AlertModePercGML`) --
     * the adaptive-music alert stingers, stored into `0x8c24d820` /
     * `0x8c24d838` by FUN_8c09edbe -- while the *scripts* supply the
     * per-level tracks. Confirming from the ROM side too: `FUN_8c09f010`
     * lives in the music subsystem (immediately below `FUN_8c09f1dc`,
     * the already-ground-truthed 21-entry music-track table) and its
     * siblings `FUN_8c09edbe`/`FUN_8c09f72a` handle the same alert
     * cues. The `_DAT_8c24d7xx`/`_DAT_8c24d8xx` block it resets is the
     * music-player state, not a message-slot template.
     *
     * So: `play_music_track(name, a, b)` -- 91 sites across 67 scripts,
     * i.e. very nearly every level sets its music through this. This
     * port has `audio64`/`positional_audio` but no music playback, so
     * the pop shape stays as-is. */
    asb_pop_int(s); asb_pop_int(s); asb_pop_ref(s);
}

static void api_610(asb_script_t *s)   /* [610] FUN_8c02ac88  set_hud_notification_slot_color (tentative) */
{
    /* DC: pops 2 ints, forwards to FUN_8c09ff64 -> FUN_8c09fe68(0,
     * param_1, param_2, ...) -- confirmed operating in the same
     * `0x8c24dxxx` global region as the already-documented HUD-
     * notification system (`API[609]`/`show_hud_notification`,
     * `API[607]`/`set_hud_notification_color` above): runs a popped
     * value through the identical clamp-toward-`1.0` utility
     * (`FUN_8c09ecb8`) `API[607]` already uses, then, selected by a
     * slot index (`0`/`1` observed), writes a 3-field group
     * (`_DAT_8c24d888`-`_8a0`, base/mid/target-shaped) -- reads as
     * setting one color channel of a specific notification slot,
     * complementing `API[607]`'s all-4-channels-at-once setter. Exact
     * argument-to-field mapping not fully unwound (the wrapper's own 2
     * popped values don't obviously cover the full 4-parameter target
     * signature -- likely a fixed-index sibling among several such
     * wrappers). 41 real corpus call sites across 15 scripts. Ground-
     * truthed via FUN_8c02ac88/FUN_8c09ff64/FUN_8c09fe68/FUN_8c09ecb8
     * (partial); see API[607]/[609] above for the shared HUD-
     * notification writeup. No such system exists on this port, so pop
     * shape was already correct (label-only fix). */
    asb_pop_int(s); asb_pop_int(s);
}

static void api_611(asb_script_t *s)   /* [611] FUN_8c02acb8  queue_music_track(name) -- was mislabeled "set_hud_notification_name" */
{
    /* DC: pops 1 ref, forwards to FUN_8c09f1a0 — now traced: sets a
     * "ready" flag (`DAT_8c151750 = 1`) and `strcpy`s the popped name
     * into `0x8c24d7e0` — the EXACT SAME fixed name buffer `API[609]`/
     * `show_hud_notification`'s own confirmed writeup already names
     * (`FUN_8c09f010` optionally copies a popped name into that same
     * address). This is the direct "pre-set the notification's name
     * before it's shown" entry point into that confirmed system.
     * Ground-truthed via FUN_8c02acb8/FUN_8c09f1a0 (cross-referenced
     * against `API[609]`'s writeup). No such HUD-notification system
     * exists on this port, so pop the ref (previous stub already did
     * this correctly — label-only fix).
     *
     * **CORRECTED 2026-08-02 (todo.md entry 37): this is MUSIC.** The
     * ROM tracing above is all correct — it really does strcpy into
     * `0x8c24d7e0` — but that buffer stopped being the HUD name buffer
     * on 2026-07-31, when entry (23) proved `API[609]` writes music
     * track names into it. That correction was simply never carried
     * over to the sibling that shares the buffer. So this handler
     * inherited a label its own evidence had already retired.
     *
     * Three independent confirmations, none of which existed before
     * entry (36) made disc 2 readable (all 5 call sites are in cd2
     * archives):
     *   * corpus — `JackWalkGM` (2), `AngelasWalkGM`, `AngelasWalkGML`
     *   * filesystem — all three exist as `STREAMS/*.ADP` streamed
     *     audio, alongside `JacksThemeEdit1GML`, `GreyWolfGML`, … the
     *     same track vocabulary `API[609]` was corrected to
     *   * ROM — `FUN_8c09f1a0` sits immediately above `FUN_8c09f1dc`,
     *     the already-ground-truthed 21-entry music-track table
     *
     * `DAT_8c151750 = 1` then reads as "a track change is pending",
     * i.e. this is the request half and something else consumes it —
     * consistent with `API[609]` doing the fuller reset itself.
     *
     * The port has `audio64`/`positional_audio` but still no music
     * playback, so the pop shape stays. Worth noting the pattern for
     * next time: when an API is corrected, grep for other handlers
     * touching the same address before considering it closed. */
    asb_pop_ref(s);
}

static void api_612(asb_script_t *s)   /* [612] FUN_8c02ace0  set_global_tint_channel(sub_index, value, mode) (tentative, low confidence) */
{
    /* DC: pops int + float + int, forwards to FUN_8c09fe68 — now
     * partially traced: clamps the float value via `FUN_8c09ecb8(0,
     * 1.0, ...)` (a 0..1 clamp helper), then, gated by a sub-index
     * (0 or 1) and a mode flag, either flat-fills one of 2 global RGB-
     * like float triples (`_DAT_8c24d888`/`88c`/`890` for sub-index 0,
     * `_DAT_8c24d894`/`898`/`89c` for sub-index 1) with the clamped
     * value, or (mode!=0 branch, not fully traced this pass) blends
     * toward it instead. Reads as a global tint/color-channel setter
     * with a set-vs-blend mode, exact semantic role (fog? ambient
     * light? screen tint?) not identified. 7 real corpus call sites
     * across 3 scripts e.g. `S22_GS_AS.ASB`/`S37_39_MALL_SF.ASB`.
     * Ground-truthed via FUN_8c02ace0/FUN_8c09fe68/FUN_8c09ecb8. No
     * such tint system exists on this port, so pop the correct shape
     * (previous stub already did this correctly — label-only fix). */
    asb_pop_int(s);
    asb_pop_float(s);
    asb_pop_int(s);
}

static void api_613(asb_script_t *s)   /* [613] FUN_8c02ad24  set_equipped_weapon_visible */
{
    /* Pop order: bool (pushed second), then the object handle. */
    int hide_all = asb_pop_int(s);
    int handle   = asb_pop_int(s);
    GameObject *obj = asb_resolve_obj(handle);
    if (!obj || !obj->aob_model) return;

    /* Every weapon submesh JACKHALFACTION.AOB can carry — see AGENTS.md.
     * The DC original always hides all of these, then separately shows
     * whichever one is "equipped" (read from a per-object type descriptor
     * this port doesn't model yet — no equip-weapon API has been found/
     * implemented, so that half is a no-op here: every weapon submesh
     * stays hidden until an equip system exists to pick one back). */
    asb_hide_weapon_surfaces(obj->aob_model);

    (void)hide_all; /* which weapon (if any) to re-show isn't modeled yet */
}

static void api_614(asb_script_t *s)   /* [614] FUN_8c02af00  set_trackable_visibility_by_index(value, b, index) (tentative) */
{
    /* DC: pops (value, b, index); if index >= 0, writes the confirmed
     * visibility-toggle byte pattern (entry+8+3) by index into a
     * previously-unseen 12-byte-stride table (DAT_8c150dec) — another
     * trackable-object visibility/registry table in the same family as
     * the player and spider visibility fields, distinct table not
     * otherwise identified; if b >= 0, also forwards to
     * FUN_8c07ba18(b, value, index). Ground-truthed via FUN_8c02af00
     * (todo.md's "Block 2 deep pass, batch 29" find — final batch,
     * 256/256 Block 2 stubs processed). That table isn't modeled on
     * this port, so pop the 3 values to keep the stack balanced
     * (previous stub popped nothing — same bug class as API[397] etc.). */
    asb_pop_int(s);
    asb_pop_int(s);
    asb_pop_int(s);
}

static void api_615(asb_script_t *s)   /* [615] recalc_resource_caps (tentative, closed) */
{
    /* DC: takes no VM operand — forwards the calling script's own
     * pointer into FUN_8c103034(0x8c2e1a14, self). Now fully closed:
     * loops 7 fixed category slots (indices 1,2,3,4,5,6,10) on the
     * confirmed player-context struct, reading each category's current
     * count (negative = unmanaged/unlimited) from a table at
     * `0x8c2e1e3c + slot*0x48`, then for managed categories fetches the
     * up-to-date cap via **FUN_8c08f608** — confirmed (via API[313]'s
     * own comment) as the exact resource/ammo-cap getter shared by the
     * `API[310]/[311]/[312]/[313]/[319]` resource-limit system. If the
     * stored current count now exceeds the fresh cap, and a global debug
     * gate (`DAT_8c14addc`) is clear, and special resource id `0x5b`
     * (plausibly an "infinite ammo" override) currently has cap `0`, it
     * clamps the stored count down to the cap. Reads as "re-clamp all
     * ammo/resource categories after a cap change" (e.g. after
     * equipping a different weapon/gadget shrinks a category's max) —
     * confirms and completes the earlier "recalculation utility, not
     * confidently named beyond that" caveat. 12 real corpus call sites,
     * e.g. LICENCE_A02.ASB. Ground-truthed via FUN_8c02af5c/
     * FUN_8c103034/FUN_8c08f608; see API[313] above for the shared cap-
     * table system.
     *
     * 2026-07-25: IMPLEMENTED as the re-clamp pass it is: walk every slot
     * and pull any amount that now exceeds its cap back down. With caps
     * unmodelled (see API[313]) this is currently a no-op in practice, but
     * it is the correct behaviour the moment a cap is ever set, and it
     * takes no VM operands so the stack shape is unchanged. */
    (void)s;
    for (int i = 0; i < g_res_count; i++)
        if (g_res[i].cap != ASB_RES_NO_CAP && g_res[i].amount > g_res[i].cap)
            g_res[i].amount = g_res[i].cap;
}

static void api_616(asb_script_t *s)   /* [616] FUN_8c02af7c  broadcast_player_position_to_all_enemies(flag 2) */
{
    /* DC: takes no VM operand — iterates the entire confirmed enemy
     * table and sets bit 2 in every enemy's state-flags field
     * level-wide, reading as a genuine global alert/alarm broadcast
     * ("raise the alarm on all enemies"). Ground-truthed via
     * FUN_8c02af7c. No enemy table exists on this port, so correct
     * empty shape already.
     *
     * SHARPENED 2026-08-14 (todo.md (216)) -- it broadcasts a POSITION, not
     * just a flag, and it has a byte-identical twin that differs in exactly
     * one value. Read from the opcodes, FUN_8c02af7c does:
     *     p = *(vec3*)0x8c2e1a64 (the player position); p.y += 80.0f
     *     *(vec3*)0x8c14b0d0 = p     the confirmed "hero's last known position"
     *     *(vec3*)0x8c235588 = p     12 bytes before the confirmed global alert
     *                                level at 0x8c235594
     *     for every enemy (0x8c14b0bc + i*0x4d3c, count 0x8c14b0cc):
     *         FUN_8c05ddcc(e, 2)     -> e[0x114] |= 2   (the Alert_others flags)
     *         *(vec3*)(e + 0x4bb0) = p   the cached-target field Alerted /
     *                                    Investigate_Enemy_Down already read
     * FUN_8c05da66 is the same routine instruction for instruction -- same
     * source, same 80.0f, same two globals, same loop, same +0x4bb0 -- except
     * it ORs **4**. It is what the searchlight (API[553], todo.md (215)) and
     * FUN_8c0705a0 call. So there are two alert flavours distinguished by one
     * bit, and the note above saying "sets bit 2" means the VALUE 2, i.e. bit
     * index 1. With twins that differ in precisely that, write the value. */
    (void)s;
}

static void api_617(asb_script_t *s)   /* [617] FUN_8c02b030  pop_int_discard_4 (confirmed) */
{
    /* DC: pops 1 int and discards it (bare statement, result unused,
     * effectively a no-op) — no return value. Ground-truthed via
     * FUN_8c02b030. Pop the value (previous stub popped nothing — same
     * bug class as API[397] etc.). */
    asb_pop_int(s);
}

static void api_618(asb_script_t *s)   /* [618] FUN_8c02b046  noop_618_final (confirmed) */
{
    /* DC: confirmed genuine no-op (empty function body, no params).
     * Ground-truthed via FUN_8c02b046 — correct shape already. This is
     * the last of the 619 CALL_API entries to be individually
     * ground-truthed in this "Block 2 deep pass" series. */
    (void)s;
}

/* ------------------------------------------------------------------ */
/* Global API dispatch table (619 entries)                            */
/* ------------------------------------------------------------------ */

const asb_api_fn g_asb_api_table[619] = {
    api_000,
    api_001,
    api_002,
    api_003,
    api_004,
    api_005,
    api_006,
    api_007,
    api_008,
    api_009,
    api_010,
    api_011,
    api_012,
    api_013,
    api_014,
    api_015,
    api_016,
    api_017,
    api_018,
    api_019,
    api_020,
    api_021,
    api_022,
    api_023,
    api_024,
    api_025,
    api_026,
    api_027,
    api_028,
    api_029,
    api_030,
    api_031,
    api_032,
    api_033,
    api_034,
    api_035,
    api_036,
    api_037,
    api_038,
    api_039,
    api_040,
    api_041,
    api_042,
    api_043,
    api_044,
    api_045,
    api_046,
    api_047,
    api_048,
    api_049,
    api_050,
    api_051,
    api_052,
    api_053,
    api_054,
    api_055,
    api_056,
    api_057,
    api_058,
    api_059,
    api_060,
    api_061,
    api_062,
    api_063,
    api_064,
    api_065,
    api_066,
    api_067,
    api_068,
    api_069,
    api_070,
    api_071,
    api_072,
    api_073,
    api_074,
    api_075,
    api_076,
    api_077,
    api_078,
    api_079,
    api_080,
    api_081,
    api_082,
    api_083,
    api_084,
    api_085,
    api_086,
    api_087,
    api_088,
    api_089,
    api_090,
    api_091,
    api_092,
    api_093,
    api_094,
    api_095,
    api_096,
    api_097,
    api_098,
    api_099,
    api_100,
    api_101,
    api_102,
    api_103,
    api_104,
    api_105,
    api_106,
    api_107,
    api_108,
    api_109,
    api_110,
    api_111,
    api_112,
    api_113,
    api_114,
    api_115,
    api_116,
    api_117,
    api_118,
    api_119,
    api_120,
    api_121,
    api_122,
    api_123,
    api_124,
    api_125,
    api_126,
    api_127,
    api_128,
    api_129,
    api_130,
    api_131,
    api_132,
    api_133,
    api_134,
    api_135,
    api_136,
    api_137,
    api_138,
    api_139,
    api_140,
    api_141,
    api_142,
    api_143,
    api_144,
    api_145,
    api_146,
    api_147,
    api_148,
    api_149,
    api_150,
    api_151,
    api_152,
    api_153,
    api_154,
    api_155,
    api_156,
    api_157,
    api_158,
    api_159,
    api_160,
    api_161,
    api_162,
    api_163,
    api_164,
    api_165,
    api_166,
    api_167,
    api_168,
    api_169,
    api_170,
    api_171,
    api_172,
    api_173,
    api_174,
    api_175,
    api_176,
    api_177,
    api_178,
    api_179,
    api_180,
    api_181,
    api_182,
    api_183,
    api_184,
    api_185,
    api_186,
    api_187,
    api_188,
    api_189,
    api_190,
    api_191,
    api_192,
    api_193,
    api_194,
    api_195,
    api_196,
    api_197,
    api_198,
    api_199,
    api_200,
    api_201,
    api_202,
    api_203,
    api_204,
    api_205,
    api_206,
    api_207,
    api_208,
    api_209,
    api_210,
    api_211,
    api_212,
    api_213,
    api_214,
    api_215,
    api_216,
    api_217,
    api_218,
    api_219,
    api_220,
    api_221,
    api_222,
    api_223,
    api_224,
    api_225,
    api_226,
    api_227,
    api_228,
    api_229,
    api_230,
    api_231,
    api_232,
    api_233,
    api_234,
    api_235,
    api_236,
    api_237,
    api_238,
    api_239,
    api_240,
    api_241,
    api_242,
    api_243,
    api_244,
    api_245,
    api_246,
    api_247,
    api_248,
    api_249,
    api_250,
    api_251,
    api_252,
    api_253,
    api_254,
    api_255,
    api_256,
    api_257,
    api_258,
    api_259,
    api_260,
    api_261,
    api_262,
    api_263,
    api_264,
    api_265,
    api_266,
    api_267,
    api_268,
    api_269,
    api_270,
    api_271,
    api_272,
    api_273,
    api_274,
    api_275,
    api_276,
    api_277,
    api_278,
    api_279,
    api_280,
    api_281,
    api_282,
    api_283,
    api_284,
    api_285,
    api_286,
    api_287,
    api_288,
    api_289,
    api_290,
    api_291,
    api_292,
    api_293,
    api_294,
    api_295,
    api_296,
    api_297,
    api_298,
    api_299,
    api_300,
    api_301,
    api_302,
    api_303,
    api_304,
    api_305,
    api_306,
    api_307,
    api_308,
    api_309,
    api_310,
    api_311,
    api_312,
    api_313,
    api_314,
    api_315,
    api_316,
    api_317,
    api_318,
    api_319,
    api_320,
    api_321,
    api_322,
    api_323,
    api_324,
    api_325,
    api_326,
    api_327,
    api_328,
    api_329,
    api_330,
    api_331,
    api_332,
    api_333,
    api_334,
    api_335,
    api_336,
    api_337,
    api_338,
    api_339,
    api_340,
    api_341,
    api_342,
    api_343,
    api_344,
    api_345,
    api_346,
    api_347,
    api_348,
    api_349,
    api_350,
    api_351,
    api_352,
    api_353,
    api_354,
    api_355,
    api_356,
    api_357,
    api_358,
    api_359,
    api_360,
    api_361,
    api_362,
    api_363,
    api_364,
    api_365,
    api_366,
    api_367,
    api_368,
    api_369,
    api_370,
    api_371,
    api_372,
    api_373,
    api_374,
    api_375,
    api_376,
    api_377,
    api_378,
    api_379,
    api_380,
    api_381,
    api_382,
    api_383,
    api_384,
    api_385,
    api_386,
    api_387,
    api_388,
    api_389,
    api_390,
    api_391,
    api_392,
    api_393,
    api_394,
    api_395,
    api_396,
    api_397,
    api_398,
    api_399,
    api_400,
    api_401,
    api_402,
    api_403,
    api_404,
    api_405,
    api_406,
    api_407,
    api_408,
    api_409,
    api_410,
    api_411,
    api_412,
    api_413,
    api_414,
    api_415,
    api_416,
    api_417,
    api_418,
    api_419,
    api_420,
    api_421,
    api_422,
    api_423,
    api_424,
    api_425,
    api_426,
    api_427,
    api_428,
    api_429,
    api_430,
    api_431,
    api_432,
    api_433,
    api_434,
    api_435,
    api_436,
    api_437,
    api_438,
    api_439,
    api_440,
    api_441,
    api_442,
    api_443,
    api_444,
    api_445,
    api_446,
    api_447,
    api_448,
    api_449,
    api_450,
    api_451,
    api_452,
    api_453,
    api_454,
    api_455,
    api_456,
    api_457,
    api_458,
    api_459,
    api_460,
    api_461,
    api_462,
    api_463,
    api_464,
    api_465,
    api_466,
    api_467,
    api_468,
    api_469,
    api_470,
    api_471,
    api_472,
    api_473,
    api_474,
    api_475,
    api_476,
    api_477,
    api_478,
    api_479,
    api_480,
    api_481,
    api_482,
    api_483,
    api_484,
    api_485,
    api_486,
    api_487,
    api_488,
    api_489,
    api_490,
    api_491,
    api_492,
    api_493,
    api_494,
    api_495,
    api_496,
    api_497,
    api_498,
    api_499,
    api_500,
    api_501,
    api_502,
    api_503,
    api_504,
    api_505,
    api_506,
    api_507,
    api_508,
    api_509,
    api_510,
    api_511,
    api_512,
    api_513,
    api_514,
    api_515,
    api_516,
    api_517,
    api_518,
    api_519,
    api_520,
    api_521,
    api_522,
    api_523,
    api_524,
    api_525,
    api_526,
    api_527,
    api_528,
    api_529,
    api_530,
    api_531,
    api_532,
    api_533,
    api_534,
    api_535,
    api_536,
    api_537,
    api_538,
    api_539,
    api_540,
    api_541,
    api_542,
    api_543,
    api_544,
    api_545,
    api_546,
    api_547,
    api_548,
    api_549,
    api_550,
    api_551,
    api_552,
    api_553,
    api_554,
    api_555,
    api_556,
    api_557,
    api_558,
    api_559,
    api_560,
    api_561,
    api_562,
    api_563,
    api_564,
    api_565,
    api_566,
    api_567,
    api_568,
    api_569,
    api_570,
    api_571,
    api_572,
    api_573,
    api_574,
    api_575,
    api_576,
    api_577,
    api_578,
    api_579,
    api_580,
    api_581,
    api_582,
    api_583,
    api_584,
    api_585,
    api_586,
    api_587,
    api_588,
    api_589,
    api_590,
    api_591,
    api_592,
    api_593,
    api_594,
    api_595,
    api_596,
    api_597,
    api_598,
    api_599,
    api_600,
    api_601,
    api_602,
    api_603,
    api_604,
    api_605,
    api_606,
    api_607,
    api_608,
    api_609,
    api_610,
    api_611,
    api_612,
    api_613,
    api_614,
    api_615,
    api_616,
    api_617,
    api_618
};


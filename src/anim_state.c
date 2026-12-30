/* anim_state.c -- (688) FUN_8c0204e8, the STAT transition; see anim_state.h. */

#include <math.h>
#include "asw_loader.h"
#include "acm_play.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "anim_state.h"
#include "aad_loader.h"
#include "ahf_manager.h"
#include "object_type.h"
#include "asb_vm.h"
#include "asb_fire.h"
#include "asb_level.h"

#define AS_MANIFESTS 8
#define AS_OBJECTS   32
#define AS_QUEUE     64

typedef struct { char path[160]; int type, space; AadManifest *man; } CachedManifest;
typedef struct {
    GameObject *obj;
    const AadManifest *man;
    int state;                      /* [1] */
    int clip;                       /* [2] */
    int q[AS_QUEUE]; int qn, qi;    /* the ring, flattened */
    int loop_last;                  /* a marker sat behind the last entry */
    /* (689) the cue track of the running clip: its EVNT list, fired in
     * frame order as event 0x20 (object, marker) */
    int cue_clip;                   /* manifest clip the cues belong to, -1 none */
    int cue_next;                   /* next marker index to fire */
} AnimState;

/* The strong definition sits in asb_api.c (API[163]'s script, else
 * API[231]'s); this weak one keeps the module linkable without it. */
__attribute__((weak)) asb_script_t *asb_cue_target_script(void) { return asb_item_interaction_script(); }

/* FUN_8c0f1d84's cue: DAT_8c151dec (the level's "_AS" interaction script,
 * -1) when set, else the level script (-2). */
/* (1325) the C callback of rec+0x1c (FUN_8c0207e0): set for the S52 bomb
 * (LAB_8c031034), Jack's adam gun (LAB_8c01ab5c) and Ramirez' spiders.  An
 * object with one takes its cues there; the corpus has no 0x20 script
 * handler for those objects either way. */
#define AS_CUE_CB 8
static struct { GameObject *obj; void (*fn)(GameObject *, int); } g_cue_cb[AS_CUE_CB];

void anim_state_set_cue_callback(GameObject *obj, void (*fn)(GameObject *, int))
{
    int free_i = -1;
    for (int i = 0; i < AS_CUE_CB; i++) {
        if (g_cue_cb[i].obj == obj) { g_cue_cb[i].fn = fn; if (!fn) g_cue_cb[i].obj = NULL; return; }
        if (!g_cue_cb[i].obj && free_i < 0) free_i = i;
    }
    if (fn && free_i >= 0) { g_cue_cb[free_i].obj = obj; g_cue_cb[free_i].fn = fn; }
}

static void fire_cue(GameObject *obj, int code)
{
    for (int i = 0; i < AS_CUE_CB; i++)
        if (g_cue_cb[i].obj == obj && g_cue_cb[i].fn) { g_cue_cb[i].fn(obj, code); return; }
    ObjectManager *mgr = objman_get_global();
    int handle = -1;
    for (int i = 0; mgr && i < mgr->count; i++) if (mgr->slots[i] == obj) { handle = i; break; }
    asb_script_t *sc = asb_cue_target_script();
    int handled = -1;
    if (sc) {
        if (asb_event_deferred()) handled = asb_script_dispatch(sc, 0x20, (uint32_t)handle, (uint32_t)code);
        else                      handled = asb_script_fire(sc, 0x20, (uint32_t)handle, (uint32_t)code);
    } else asb_event_to_level_script(0x20, (uint32_t)handle, (uint32_t)code);
    static int said = 0;
    if (said < 8) { said++;
        fprintf(stderr, "[animstate] '%s': cue %d -> event 0x20 to '%s' (%s)\n", obj->name, code,
                sc && sc->name ? sc->name : "the level script", handled == 1 ? "handled" : handled == 0 ? "no handler" : "sent"); }
}

static const AadEventList *cues_of(const AadManifest *m, int clip)
{
    for (int i = 0; i < m->event_count; i++) if (m->events[i].clip == clip) return &m->events[i];
    return NULL;
}

/* fire what the animation's frame has reached; `ended` = the clip held
 * its last frame, so everything left (including "last frame" = -1) goes */
static void cue_advance(AnimState *r, int ended)
{
    if (r->cue_clip < 0) return;
    const AadEventList *ev = cues_of(r->man, r->cue_clip);
    if (!ev) { r->cue_clip = -1; return; }
    GameObject *o = r->obj;
    const AoaClip *clip = (o->anim && o->anim_clip >= 0 && o->anim_clip < o->anim->clip_count) ? &o->anim->clips[o->anim_clip] : NULL;
    int frame = clip ? (int)(o->anim_time * clip->fps) : 0;
    int last  = clip ? clip->frame_count - 1 : 0;
    while (r->cue_next < ev->n_markers) {
        int f = ev->markers[r->cue_next].frame;
        if (f < 0) f = last;
        if (!ended && frame < f) break;
        fire_cue(o, ev->markers[r->cue_next].marker_id);
        r->cue_next++;
    }
    if (r->cue_next >= ev->n_markers) r->cue_clip = -1;
}

/* asb_api.c's archive swap for a type registered elsewhere (699) */
__attribute__((weak)) int asb_named_res_swap_in(int handle) { (void)handle; return 0; }

static CachedManifest g_man[AS_MANIFESTS];
static int g_man_next;
static AnimState g_obj[AS_OBJECTS];

void anim_state_register(int type, int space, const AadManifest *m)
{
    if (!m) return;
    CachedManifest *c = NULL;
    for (int i = 0; i < AS_MANIFESTS; i++)
        if (g_man[i].man && g_man[i].type == type && g_man[i].space == space && !g_man[i].path[0]) { c = &g_man[i]; break; }
    if (!c) { c = &g_man[g_man_next++ % AS_MANIFESTS]; free(c->man); c->man = NULL; }
    c->man = malloc(sizeof(*m));
    if (!c->man) return;
    memcpy(c->man, m, sizeof(*m));
    c->type = type; c->space = space; c->path[0] = 0;
}

/* (704) the manifest the DYNO loop already parsed, by the .AAD's archive
 * path -- S14_FA's gate booms live in FACTORYAREA.AHF, which is mounted
 * only while the world is built; by the time API[514] asks, the script
 * archive is back and the lookup below cannot see the file. */
void anim_state_register_path(const char *aad_path, const AadManifest *m)
{
    if (!aad_path || !m) return;
    CachedManifest *c = NULL;
    for (int i = 0; i < AS_MANIFESTS; i++)
        if (g_man[i].man && strcasecmp(g_man[i].path, aad_path) == 0) { c = &g_man[i]; break; }
    if (!c) { c = &g_man[g_man_next++ % AS_MANIFESTS]; free(c->man); c->man = NULL; }
    c->man = malloc(sizeof(*m));
    if (!c->man) return;
    memcpy(c->man, m, sizeof(*m));
    c->type = -1; c->space = -1; snprintf(c->path, sizeof(c->path), "%s", aad_path);
}

/* The type's manifest (API[82]), else Object\<dir><name>.AAD next to the
 * model (the DYNO / DOOR / ITEM loops), parsed once per level. */
static const AadManifest *manifest_for(const GameObject *obj)
{
    char path[160];
    for (int i = 0; i < AS_MANIFESTS; i++)
        if (g_man[i].man && !g_man[i].path[0] && g_man[i].type == obj->type_handle &&
            g_man[i].space == obj->type_space) return g_man[i].man;
    size_t n = strlen(obj->aob_path);
    if (n < 5 || n >= sizeof(path) || strcasecmp(obj->aob_path + n - 4, ".AOB") != 0) return NULL;
    memcpy(path, obj->aob_path, n + 1);
    memcpy(path + n - 4, ".AAD", 4);
    for (int i = 0; i < AS_MANIFESTS; i++)
        if (g_man[i].man && strcasecmp(g_man[i].path, path) == 0) return g_man[i].man;
    /* (704) a model spawned out of another archive (API[50]'s explicit
     * ids: FACTORYAREA's GATEBOM_BA under S14_FA) keeps its manifest
     * there too */
    int swapped = asb_named_res_swap_in(obj->type_handle);
    int found = game_ahf_find_entry(path) != NULL;
    const uint8_t *d = found ? (const uint8_t *)game_ahf_entry_data() : NULL;
    int len = found ? game_ahf_entry_size() : 0;
    AadManifest *m = found ? calloc(1, sizeof(*m)) : NULL;
    int ok = m && d && len > 0 && aad_parse(m, d, (size_t)len);
    if (swapped) game_ahf_swap_restore();
    if (!ok) { free(m); return NULL; }
    CachedManifest *c = &g_man[g_man_next++ % AS_MANIFESTS];
    free(c->man);
    c->man = m; c->type = -1; c->space = -1; snprintf(c->path, sizeof(c->path), "%s", path);
    return m;
}

static AnimState *record_for(GameObject *obj, int create)
{
    AnimState *free_slot = NULL;
    for (int i = 0; i < AS_OBJECTS; i++) {
        if (g_obj[i].obj == obj) return &g_obj[i];
        if (!g_obj[i].obj && !free_slot) free_slot = &g_obj[i];
    }
    if (!create || !free_slot) return NULL;
    memset(free_slot, 0, sizeof(*free_slot));
    free_slot->obj = obj; free_slot->state = -1; free_slot->clip = -1; free_slot->cue_clip = -1;
    return free_slot;
}

static int is_marker(uint16_t e) { return (e & 0x8002) == 0x8002; }

/* index of `clip` in the node's A list, stepping over marker pairs */
static int find_in_a(const AadStatNode *n, int clip)
{
    for (int i = 0; i < n->n_a; i++) {
        if (is_marker(n->a[i])) { i += 2; continue; }
        if (n->a[i] == clip) return i;
    }
    return -1;
}

static void push(AnimState *r, int clip)
{
    if (r->qn < AS_QUEUE) r->q[r->qn++] = clip;
}

/* the clip by its manifest name -- the object's clips carry their file
 * basenames, upper-cased (aoa_append_clip_from_path) */
static int obj_clip_by_name(const GameObject *obj, const char *name)
{
    if (!obj->anim) return -1;
    for (int i = 0; i < obj->anim->clip_count; i++)
        if (strcasecmp(obj->anim->clips[i].name, name) == 0) return i;
    return -1;
}

static void start_clip(AnimState *r, int clip, int loop)
{
    const AadManifest *m = r->man;
    if (clip < 0 || clip >= m->clip_count) return;
    int idx = obj_clip_by_name(r->obj, m->clip_names[clip]);
    if (idx < 0) {
        /* an object spawned by type (API[14]) carries no clips yet: the
         * type's set (API[82] loaded it) has the file */
        const char *p = objtype_clip_path(r->obj->type_handle, r->obj->type_space, m->clip_names[clip]);
        if (p && p[0]) {
            int swapped = asb_named_res_swap_in(r->obj->type_handle);
            obj_append_anim_clip(r->obj, p);
            if (swapped) game_ahf_swap_restore();
            idx = obj_clip_by_name(r->obj, m->clip_names[clip]);
        }
    }
    if (idx < 0) {
        fprintf(stderr, "[animstate] '%s': clip '%s' is not on the object\n", r->obj->name, m->clip_names[clip]);
        return;
    }
    if (idx == r->obj->anim_clip) { r->obj->anim_time = 0.0f; r->obj->anim_playing = 1; }
    else obj_blend_to_clip(r->obj, idx);
    r->obj->anim_once = loop ? 0 : 1;
    r->cue_clip = cues_of(m, clip) ? clip : -1; r->cue_next = 0;
    cue_advance(r, 0);                          /* frame-0 markers fire at once */
    static int said = 0;
    if (said < 8) { said++;
        fprintf(stderr, "[animstate] '%s': clip %d '%s' (%d frames)%s\n", r->obj->name, idx,
                r->obj->anim->clips[idx].name, r->obj->anim->clips[idx].frame_count, loop ? ", loop" : ", once"); }
}

int anim_state_transition(GameObject *obj, int target)
{
    if (!obj) return 0;
    const AadManifest *m = manifest_for(obj);
    if (!m || target < 0 || target >= m->stat_count) {
        static int said = 0;
        if (said < 6) { said++;
            fprintf(stderr, "[animstate] '%s' (%s): no STAT node %d (%s)\n", obj->name, obj->aob_path, target,
                    m ? "manifest has fewer" : "no manifest next to the model"); }
        return 0;
    }
    AnimState *r = record_for(obj, 1);
    if (!r) return 0;
    r->man = m;
    if (target == r->state) return 0;

    const AadStatNode *T = &m->stat[target];
    const AadStatNode *C = r->state >= 0 ? &m->stat[r->state] : NULL;
    int abort_cur = (T->flags & 4) != 0;         /* bVar6 */
    int hold_cur  = C && (C->flags & 8) != 0;    /* bVar7 */
    int at = -1;
    if (!C || abort_cur || hold_cur) { r->qn = 0; r->qi = 0; r->loop_last = 0; }
    if (C && !abort_cur) {
        int from = 0;
        if (C->n_b > 0 && r->clip == C->b[0]) from = 1;
        at = find_in_a(T, r->clip);
        if (at >= 0) from = C->n_b;
        for (; from < C->n_b; from++) {
            int e = C->b[from];
            int in_t = find_in_a(T, e) >= 0;
            if (!hold_cur) push(r, e);
            if (in_t) break;
        }
    }
    if (at > 1 && is_marker(T->a[at - 2])) at -= 3;
    int last = r->clip;
    for (int i = at + 1; i < T->n_a; i++) {
        if (is_marker(T->a[i])) { r->loop_last = 1; i += 2; continue; }
        push(r, T->a[i]); last = T->a[i];
    }
    r->clip = last; r->state = target;
    fprintf(stderr, "[animstate] '%s': -> state %d (%s), %d clip(s) queued%s\n", obj->name, target,
            T->n_a > 0 && T->a[0] < m->clip_count ? m->clip_names[T->a[0]] : "?",
            r->qn - r->qi, r->loop_last ? ", looping" : "");
    /* a queue that just began: start it now rather than a frame later */
    if (r->qi < r->qn && (!obj->anim_playing || abort_cur || !C)) {
        int c = r->q[r->qi++];
        start_clip(r, c, r->qi == r->qn && r->loop_last);
    }
    return 1;
}

/* HH_ANIMSTATE_TEST="<frame>:<object name>:<state>,..." -- a transition
 * from the outside, for a headless look at the queue (frames = calls). */
static void test_script(void)
{
    static const char *script = NULL; static int parsed = 0; static int fr = 0;
    if (!parsed) { parsed = 1; script = getenv("HH_ANIMSTATE_TEST"); }
    fr++;
    const char *c = script;
    while (c && *c) {
        long f = strtol(c, (char **)&c, 10);
        if (*c != ':') break;
        c++;
        char name[64]; size_t k = 0;
        while (*c && *c != ':' && k + 1 < sizeof(name)) name[k++] = *c++;
        name[k] = 0;
        if (*c != ':') break;
        long st = strtol(c + 1, (char **)&c, 10);
        if (f == fr) {
            ObjectManager *mgr = objman_get_global();
            int hit = 0;
            for (int i = 0; mgr && i < mgr->count; i++) {
                GameObject *o = mgr->slots[i];
                if (o && strcasecmp(o->name, name) == 0) { hit++; anim_state_transition(o, (int)st); }
            }
            fprintf(stderr, "[animstate] test: frame %ld '%s' -> state %ld (%d object(s))\n", f, name, st, hit);
        }
        if (*c == ',') c++;
    }
}

/* (1992) FUN_8c0f1d84, 0x8c0f2526..0x8c0f2576: an object the clip player poses
 * (obj+0x1e5 == 2) stands every tick at y = FUN_8c077d9c(x, z) + obj+0x1c0,
 * +0x1c0 being the clip's HGT_, whatever height the script gave it; only the
 * figures of a cutscene (+0x1e8 5 / 6) keep the track's own.  S22_GS puts the
 * dead informer in the burning car at y = 0: on the DC his hip is at 560.69 =
 * 527.44 + 33.25 (three savestates), the port had him five metres under the
 * road.  The port keeps a figure's position at the feet and adds the hip
 * height at the root bone (object.c, rigs of 20 bones and more), so only the
 * ground goes in here.  Props with fewer bones hang at their place: left
 * alone.  HH_ANIM_GROUND_OLD=1 = alt, HH_ANIM_GROUND_TRACE=1 lists them all. */
static void stand_on_ground(GameObject *o)
{
    static int old = -1, tr = 0;
    if (old < 0) { const char *e = getenv("HH_ANIM_GROUND_OLD"); old = e && e[0] == '1'; tr = getenv("HH_ANIM_GROUND_TRACE") != NULL; }
    if (old || !o->anim || o->anim_clip < 0 || o->anim_clip >= o->anim->clip_count) return;
    ObjectManager *om = objman_get_global(); int slot = -1;
    for (int i = 0; om && i < om->count; i++) if (om->slots[i] == o) { slot = i; break; }
    if (slot < 0 || acm_play_is_actor(slot)) return;
    const AoaClip *c = &o->anim->clips[o->anim_clip];
    float gy;
    if (!asw_ground_probe(o->pos[0], o->pos[1], o->pos[2], &gy, NULL)) return;   /* the ROM takes 0 */
    /* (2040) the S52 bomb case has more bones than a man (its keys): lifted
     * 12.8, its code board left the picture.  HH_BOMBCASE_GROUND_OLD=1 = alt. */
    static int bc = -1;
    if (bc < 0) { const char *e = getenv("HH_BOMBCASE_GROUND_OLD"); bc = e && e[0] == '1'; }
    int rig = c->bone_count >= 20 && (bc || !strcasestr(o->name, "BombCase"));
    if (tr && fabsf(gy - o->pos[1]) > 0.5f)
        fprintf(stderr, "[animboden] '%s' %s: Boden %.1f, HGT %.1f, Lage y %.1f%s\n", o->name, c->name, gy,
                c->height_track ? c->height_track[0] : 0.0f, o->pos[1], rig ? "" : " (Requisite, bleibt)");
    if (rig) o->pos[1] = gy;
}

void anim_state_tick(void)
{
    test_script();
    for (int i = 0; i < AS_OBJECTS; i++) {
        AnimState *r = &g_obj[i];
        if (!r->obj) continue;
        cue_advance(r, !r->obj->anim_playing);
        stand_on_ground(r->obj);
        if (r->qi >= r->qn) continue;
        if (r->obj->anim_playing) continue;          /* the current clip still runs */
        int c = r->q[r->qi++];
        start_clip(r, c, r->qi == r->qn && r->loop_last);
    }
}

void anim_state_forget(GameObject *obj)
{
    for (int i = 0; i < AS_OBJECTS; i++) if (g_obj[i].obj == obj) memset(&g_obj[i], 0, sizeof(g_obj[i]));
}

void anim_state_reset(void)
{
    memset(g_obj, 0, sizeof(g_obj));
    memset(g_cue_cb, 0, sizeof(g_cue_cb));
    for (int i = 0; i < AS_MANIFESTS; i++) { free(g_man[i].man); g_man[i].man = NULL; g_man[i].path[0] = 0; }
    g_man_next = 0;
}

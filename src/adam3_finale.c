/* (1725) Jack with Adam's gun.  See adam3_finale.h. */
#include "adam3_finale.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "agd_loader.h"
#include "aob_loader.h"
#include "camera.h"
#include "camera_script.h"
#include "game_mode.h"
#include "hero_weapon.h"
#include "morph_anim.h"
#include "object.h"
#include "positional_audio.h"
#include "video_mode.h"

void asb_event_to_level_script(uint32_t event, uint32_t arg0, uint32_t arg1);

#define GUN_AOB  "HEADHUNTER\\OBJECT\\LAB\\ADAM_GUN_FINAL_CUT.AOB"
#define GUN_AOA  "HEADHUNTER\\OBJECT\\LAB\\ADAM_GUN_FINAL_CUT.AOA"
#define JACK_AOA "HEADHUNTER\\OBJECT\\LAB\\JACK_ADAM_GUN.AOA"
#define GUN_DYNO 14                    /* FUN_8c0567f8(0xe) */
#define CUE_CHARGE 94                  /* JACK_ADAM_GUN.AAD, cue 0 */

static struct {
    int ready, gun, adam, active, weapon, last;
} F = { 0, -1, -1, 0, 0, -1 };

static GameObject *obj_of(int handle)
{
    ObjectManager *mgr = objman_get_global();
    return (mgr && handle >= 0 && handle < mgr->count) ? mgr->slots[handle] : NULL;
}

static void show(GameObject *o, int on)
{
    if (!o) return;
    if (on) o->flags |= OBJ_FLAG_VISIBLE; else o->flags &= ~OBJ_FLAG_VISIBLE;
}

static int clip_of(const GameObject *o, const char *name)
{
    if (!o || !o->anim) return -1;
    for (int i = 0; i < o->anim->clip_count; i++)
        if (strncasecmp(o->anim->clips[i].name, name, strlen(name)) == 0) return i;
    return -1;
}

void a3f_init(int adam3_object)
{
    F.adam = adam3_object;
    if (F.ready) return;
    ObjectManager *mgr = objman_get_global();
    GameObject *o = mgr ? objman_create_from_aob(mgr, GUN_AOB, 0.0f, 0.0f, 0.0f, 1.0f) : NULL;
    F.ready = -1; F.gun = -1;
    if (o && o->aob_model) {
        for (int i = 0; i < mgr->count; i++) if (mgr->slots[i] == o) { F.gun = i; break; }
        show(o, 0);
        o->hit_off = 1;
        if (clip_of(o, "ADAM_GUN_FINAL_CUT") < 0) obj_append_anim_clip(o, GUN_AOA);
        for (int i = 0; getenv("HH_ADAM_TRACE") && o->anim && i < o->anim->clip_count; i++)
            fprintf(stderr, "[finale] Waffenclip %d '%s' %d Bilder\n", i, o->anim->clips[i].name, o->anim->clips[i].frame_count);
        int hz60 = video_tick_rate() == 30;
        aob_set_surface_visible_by_name(o->aob_model, "Adamgun_linkdummy", 0);
        aob_set_surface_visible_by_name(o->aob_model, "Laser_1_Charge50hz", !hz60);
        aob_set_surface_visible_by_name(o->aob_model, "Laser_1_Charge60hz", hz60);
        F.ready = 1;
    }
    fprintf(stderr, "[finale] Waffe %d (%d Clips), Adam3 %d, liegende Waffe %d\n", F.gun,
            o && o->anim ? o->anim->clip_count : 0, F.adam, agd_dyno_object_from_id(GUN_DYNO));
}

int a3f_active(void) { return F.active; }

int a3f_start(GameObject *hero)
{
    GameObject *gun = obj_of(F.gun), *adam = obj_of(F.adam);
    if (F.ready != 1 || !hero || !gun || !adam || F.active) return 0;
    if (clip_of(hero, "JACK_ADAM_GUN") < 0) obj_append_anim_clip(hero, JACK_AOA);
    int c = clip_of(hero, "JACK_ADAM_GUN");
    if (c < 0) { fprintf(stderr, "[finale] JACK_ADAM_GUN fehlt\n"); return 0; }
    F.active = 1; F.last = -1;
    F.weapon = hero_weapon_current();
    hero_weapon_select(0);
    show(obj_of(agd_dyno_object_from_id(GUN_DYNO)), 0);
    float yaw = obj_yaw_for_direction(adam->pos[0] - hero->pos[0], adam->pos[2] - hero->pos[2]);
    hero->rot[1] = gun->rot[1] = yaw;
    /* Jack's object position is his pelvis on the DC, 97.6 over the floor
     * (1411); the port keeps the feet */
    obj_set_pos(gun, hero->pos[0], hero->pos[1] + 97.6f, hero->pos[2]);
    obj_blend_to_clip(hero, c);
    hero->anim_once = 1; hero->anim_time = 0.0f;
    int gc = clip_of(gun, "ADAM_GUN_FINAL_CUT");
    if (gc >= 0) {
        gun->anim_clip = gc; gun->anim_time = 0.0f; gun->anim_once = 1; gun->anim_playing = 1;
    }
    morph_anim_restart(gun);
    show(gun, 1);
    game_mode_set(0x11);
    camera_slot_attach(0, F.adam, 0.0f, 0.0f, 0.0f);      /* FUN_8c033660 */
    camera_script_boss_track(1, adam);                    /* (1939) FUN_8c03550c(1) */
    camera_slot_request(0, 0x11);
    fprintf(stderr, "[finale] Jack hebt Adams Waffe: %d Bilder, Adam3 %.0f entfernt\n",
            hero->anim->clips[c].frame_count, hypotf(adam->pos[0] - hero->pos[0], adam->pos[2] - hero->pos[2]));
    return 1;
}

static void stop(GameObject *hero)
{
    F.active = 0;
    show(obj_of(F.gun), 0);
    if (hero) {
        hero->anim_once = 0;
        if (hero->anim && hero->anim->clip_count > 0) obj_blend_to_clip(hero, 0);
    }
}

void a3f_drop(GameObject *hero)
{
    if (!F.active) return;
    stop(hero);
    game_mode_set(5);
    hero_weapon_select(F.weapon);
    show(obj_of(agd_dyno_object_from_id(GUN_DYNO)), 1);
    camera_slot_request(8, 5);
    fprintf(stderr, "[finale] getroffen bei Bild %d: die Waffe faellt\n", F.last);
}

int a3f_hero_tick(GameObject *hero, float dt)
{
    (void)dt;
    if (!F.active || !hero) return 0;
    int c = clip_of(hero, "JACK_ADAM_GUN");
    if (c < 0) { a3f_drop(hero); return 0; }
    if (hero->anim_clip != c) { obj_blend_to_clip(hero, c); hero->anim_once = 1; }
    const AoaClip *k = &hero->anim->clips[c];
    int f = (int)(hero->anim_time * (float)k->fps);
    if (!hero->anim_playing || f > k->frame_count - 1) f = k->frame_count - 1;
    if (F.last < CUE_CHARGE && f >= CUE_CHARGE)
        pos_audio_emitter_start("Weapons\\charge", hero->pos[0], hero->pos[1], hero->pos[2], 10000.0f, 10000.0f, 1.0f, 0, 1);
    if (F.last < k->frame_count - 1 && f >= k->frame_count - 1) {
        F.last = f;
        fprintf(stderr, "[finale] Schuss: Ereignis 8 an das Levelskript\n");
        asb_event_to_level_script(8, (uint32_t)-1, (uint32_t)-1);
        return 1;
    }
    F.last = f;
    return 1;
}

void a3f_reset(void)
{
    memset(&F, 0, sizeof F);
    F.gun = F.adam = F.last = -1;
}

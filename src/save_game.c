/* save_game.c -- (678) the saved game, see save_game.h. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <stdint.h>
#include <sys/stat.h>
#include "document_db.h"
#include "save_game.h"
#include "player_hp.h"
#include "game_stats.h"
#include "skillpoint_hud.h"
#include "punch_grid.h"
#include "asb_level.h"
#include "inventory.h"
#include "hero_weapon.h"
#include "ui_text.h"
#include "ahf_manager.h"
#include "locale.h"
#include "pause_menu.h"
#include "kamui2.h"
#include "vfs.h"

#define SAVE_MAGIC   "HHSV"
#define SAVE_VERSION 1
/* (796) HH_SAVE_DIR redirects the directory, so a headless test never
 * touches the player's own saves/ */
static const char *save_dir(void)
{
    const char *e = getenv("HH_SAVE_DIR");
    if (e && *e) return e;
    /* (1889) A run without a window is a test, whatever its script forgot: a
     * level chain through S65_MOVIE saved over the player's slot 1. */
    const char *vd = getenv("SDL_VIDEODRIVER");
    if (vd && (!strcmp(vd, "offscreen") || !strcmp(vd, "dummy"))) {
        static char tmp[256];
        const char *t = getenv("TMPDIR");
        if (!tmp[0]) snprintf(tmp, sizeof tmp, "%s/hh_test_saves", t && *t ? t : "/tmp");
        return tmp;
    }
    return "saves";
}
#define SAVE_DIR save_dir()

static void slot_path(int slot, char *out, size_t cap)
{
    snprintf(out, cap, "%s/H_HUNTER_%03d.sav", SAVE_DIR, slot + 1);     /* s_H_HUNTER_001 */
}

/* the archive's base name: "AHFDATA_S22_GS.AHF" -> "S22_GS" */
void save_game_scene_name(char *out, size_t cap)
{
    const char *n = game_ahf_get_name();
    if (!n) n = "";
    if (strncasecmp(n, "AHFDATA_", 8) == 0) n += 8;
    snprintf(out, cap, "%s", n);
    size_t l = strlen(out);
    if (l > 4 && strcasecmp(out + l - 4, ".AHF") == 0) out[l - 4] = 0;
}

/* (1797) Which disc a level is on: the installation keeps each disc's
 * archives apart (archives/cd1/, archives/cd2/, vfs.h), even for a disc
 * that discs= switches off.  A level on one disc only decides; the 26
 * archives on both (LICENCE_*, VRMENU, RACE, ...) and a missing
 * installation keep `fallback`, the header's number -- which a direct
 * start into a disc 2 level used to leave at 1. */
static int level_disc(const char *scene, int fallback)
{
    const char *root = vfs_install_dir();
    int on = 0;
    if (root && scene && scene[0]) {
        for (int d = 1; d <= 2; d++) {
            char p[512]; struct stat st;
            snprintf(p, sizeof p, "%s/archives/cd%d/%s.lst", root, d, scene);
            if (stat(p, &st) == 0) on |= d;
        }
    }
    if (on == 1 || on == 2) return on;
    return fallback == 2 ? 2 : 1;
}

static int read_header(FILE *f, SaveHeader *h)
{
    char magic[4]; uint32_t ver;
    memset(h, 0, sizeof(*h));
    if (fread(magic, 1, 4, f) != 4 || memcmp(magic, SAVE_MAGIC, 4) != 0) return 0;
    if (fread(&ver, 4, 1, f) != 1 || ver != SAVE_VERSION) return 0;
    if (fread(&h->character, 4, 1, f) != 1) return 0;
    if (fread(h->stamp, 1, sizeof(h->stamp), f) != sizeof(h->stamp)) return 0;
    if (fread(h->caption, 1, sizeof(h->caption), f) != sizeof(h->caption)) return 0;
    if (fread(&h->disc, 4, 1, f) != 1) return 0;
    if (fread(h->scene, 1, sizeof(h->scene), f) != sizeof(h->scene)) return 0;
    if (fread(&h->ngplus, 4, 1, f) != 1) return 0;
    h->stamp[sizeof(h->stamp) - 1] = 0; h->caption[sizeof(h->caption) - 1] = 0; h->scene[sizeof(h->scene) - 1] = 0;
    h->disc = level_disc(h->scene, h->disc);       /* (1797) */
    h->valid = 1;
    return 1;
}

int save_game_header(int slot, SaveHeader *h)
{
    char path[256];
    if (slot < 0 || slot >= SAVE_SLOTS) return 0;
    slot_path(slot, path, sizeof(path));
    FILE *f = fopen(path, "rb");
    if (!f) { if (h) memset(h, 0, sizeof(*h)); return 0; }
    SaveHeader tmp;
    int ok = read_header(f, &tmp);
    fclose(f);
    if (h) *h = tmp;
    return ok;
}

int save_game_count(void)
{
    int n = 0;
    for (int i = 0; i < SAVE_SLOTS; i++) if (save_game_header(i, NULL)) n++;
    return n;
}

int save_game_slot_of(int i)
{
    int n = 0;
    for (int s = 0; s < SAVE_SLOTS; s++)
        if (save_game_header(s, NULL)) { if (n == i) return s; n++; }
    return -1;
}

int save_game_write(int slot)
{
    char path[256];
    if (slot < 0 || slot >= SAVE_SLOTS) return 0;
    mkdir(SAVE_DIR, 0755);
    slot_path(slot, path, sizeof(path));
    FILE *f = fopen(path, "wb");
    if (!f) { fprintf(stderr, "[save] cannot write %s\n", path); return 0; }

    SaveHeader h; memset(&h, 0, sizeof(h));
    h.character = asb_get_active_character();
    time_t now = time(NULL); struct tm *tm = localtime(&now);
    if (tm) snprintf(h.stamp, sizeof(h.stamp), "%02d/%02d/%d %02d:%02d",       /* 0x8c140f60 */
                     tm->tm_mday, tm->tm_mon + 1, tm->tm_year + 1900, tm->tm_hour, tm->tm_min);
    snprintf(h.caption, sizeof(h.caption), "%s", ui_text_subtitle() ? ui_text_subtitle() : "");
    h.ngplus = save_game_ngplus();                                            /* +0x2c64 */
    if (h.ngplus) {                         /* 0x8c09c62c: strncat(Ort, " V%d" (N+1), 3) */
        char v[16]; snprintf(v, sizeof(v), " V%d", h.ngplus + 1);
        if (strlen(h.caption) + 4 <= sizeof(h.caption)) strncat(h.caption, v, 3);
    }
    h.disc = save_game_disc();                  /* (1672) 0x8c15174c, war fest 1 */
    AsbCheckpointSave ck; memset(&ck, 0, sizeof(ck));
    const int from_ck = asb_save_from_checkpoint(&ck);   /* (1793) FUN_8c09c5ec: the snapshot */
    if (from_ck) snprintf(h.scene, sizeof(h.scene), "%s", ck.scene);
    else save_game_scene_name(h.scene, sizeof(h.scene));
    /* (1672) Ende von Disc 1: der Levelname der Momentaufnahme (SXX_AQ_MAIN,
     * API[229] vor API[58]), nicht das laufende S65_MOVIE */
    asb_disc_end_continue(h.scene, sizeof(h.scene), NULL, NULL);
    h.disc = level_disc(h.scene, h.disc);       /* (1797) the level's own disc, as on the DC */
    uint32_t ver = SAVE_VERSION;
    int ok = fwrite(SAVE_MAGIC, 1, 4, f) == 4 && fwrite(&ver, 4, 1, f) == 1 &&
             fwrite(&h.character, 4, 1, f) == 1 &&
             fwrite(h.stamp, 1, sizeof(h.stamp), f) == sizeof(h.stamp) &&
             fwrite(h.caption, 1, sizeof(h.caption), f) == sizeof(h.caption) &&
             fwrite(&h.disc, 4, 1, f) == 1 &&
             fwrite(h.scene, 1, sizeof(h.scene), f) == sizeof(h.scene) &&
             fwrite(&h.ngplus, 4, 1, f) == 1 &&
             asb_state_serialize(f) && inventory_serialize(f, from_ck);
    /* (796) FUN_8c0dc9a8: _DAT_8c2d0390 = ctx+0x1ac, the weapon carried.
     * Appended after the inventory so a file without it still loads. */
    if (ok) { int32_t w = from_ck ? ck.weapon : hero_weapon_current(); ok = fwrite(&w, 4, 1, f) == 1; }
    /* (851) FUN_8c0dc9a8: _DAT_8c2d0394 = DAT_8c15143c, das Stanzgitter.
     * Hinter der Waffe, aus demselben Grund. */
    if (ok) { uint32_t g = from_ck ? ck.grid : punch_grid_value(); ok = fwrite(&g, 4, 1, f) == 1; }
    if (ok) ok = game_stats_write(f);                    /* (1763) 0x8c2cf04c + 0x134c */
    if (ok) { float hp = from_ck ? ck.hp : player_hp_get(); ok = fwrite(&hp, 4, 1, f) == 1; }   /* (1777) 0x8c2cf060 */
    if (ok) { int32_t cam = from_ck ? ck.cam : -1; ok = fwrite(&cam, 4, 1, f) == 1; }   /* (1793) 0x8c2cf05c */
    if (ok) { float p = from_ck ? ck.points : skillpoint_hud_value(); ok = fwrite(&p, 4, 1, f) == 1; }   /* (1794) 0x8c2d1c2c */
    if (ok) ok = inventory_serialize_second(f, from_ck);                      /* (1795) 0x8c2cfb90 */
    fclose(f);
    if (!ok) { remove(path); fprintf(stderr, "[save] write failed: %s\n", path); return 0; }
    fprintf(stderr, "[save] slot %d written: %s '%s' (%s) %s, %s\n", slot + 1, h.scene, h.caption, h.stamp, path,
            from_ck ? "checkpoint state" : "live state");
    return 1;
}

int save_game_delete(int slot)
{
    char path[256];
    if (slot < 0 || slot >= SAVE_SLOTS) return 0;
    slot_path(slot, path, sizeof(path));
    return remove(path) == 0;
}

/* FUN_8c0dcb04's reload path: the state back, then the scene with the
 * saved place as its entry transform. */
static int s_ngplus = -1;

int save_game_ngplus(void)
{
    if (s_ngplus < 0) { const char *e = getenv("HH_NGPLUS"); s_ngplus = e ? atoi(e) : 0; if (s_ngplus < 0) s_ngplus = 0; }
    return s_ngplus;
}

void save_game_set_ngplus(int n) { s_ngplus = n < 0 ? 0 : n; }

static int s_disc = 1;
int  save_game_disc(void) { return s_disc; }
void save_game_set_disc(int disc) { if (disc == 1 || disc == 2) s_disc = disc; }

static int s_refused_disc;

int save_game_refused_disc(void) { return s_refused_disc; }

int save_game_load(int slot)
{
    char path[256];
    s_refused_disc = 0;
    if (slot < 0 || slot >= SAVE_SLOTS) return 0;
    slot_path(slot, path, sizeof(path));
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    SaveHeader h;
    float pos[3] = { 0, 0, 0 }, yaw = 0.0f;
    /* (1796) The DC refuses a save of the other disc.  Here that is a level
     * whose archive is missing, e.g. a disc 2 save with discs=1: say so before
     * anything is changed, instead of fading the title out into nothing. */
    if (read_header(f, &h) && h.scene[0] && !game_level_exists(h.scene)) {
        fclose(f);
        fprintf(stderr, "[save] slot %d: level '%s' (disc %d) is not available -- check discs= in headhunter.cfg and the installation\n",
                slot + 1, h.scene, h.disc);
        s_refused_disc = h.disc;
        return 0;
    }
    rewind(f);
    /* (1797) FUN_8c117b2a reads the whole file into 0x8c2f14c8 and only on
     * success lets FUN_8c09c6c2 apply it.  The readers here write while
     * they read, so keep the live flags and banks and put them back if the
     * file ends early -- a failed load leaves nothing behind. */
    {   /* (1798) HH_ARMOUR_BEFORE_LOAD=<v>: armour left over from a previous game */
        const char *a = getenv("HH_ARMOUR_BEFORE_LOAD");
        if (a) { player_hp_armour_set((float)atof(a)); fprintf(stderr, "[save] armour before the load: %.1f\n", player_hp_armour()); }
    }
    char *undo = NULL; size_t undo_n = 0;
    FILE *u = open_memstream(&undo, &undo_n);
    int have_undo = u && asb_state_serialize_live(u) && inventory_serialize(u, 0) && inventory_serialize_second(u, 0);
    if (u) fclose(u);
    int ok = read_header(f, &h) && asb_state_deserialize(f, pos, &yaw) && inventory_deserialize(f);
    if (!ok && have_undo) {
        const char *old = getenv("HH_LOAD_UNDO_OLD");    /* 1 = before (1797): keep what was read */
        FILE *r = (old && old[0] == '1') ? NULL : fmemopen(undo, undo_n, "rb");
        int back = r && asb_state_deserialize(r, NULL, NULL) && inventory_deserialize(r);
        if (back) inventory_deserialize_second(r);
        if (r) fclose(r);
        char *chk = NULL; size_t chk_n = 0;              /* the same bytes again? */
        FILE *c = open_memstream(&chk, &chk_n);
        if (c) { asb_state_serialize_live(c); inventory_serialize(c, 0); inventory_serialize_second(c, 0); fclose(c); }
        fprintf(stderr, "[save] slot %d: read failed, previous state %s (%zu bytes, %s)\n", slot + 1,
                back ? "restored" : "NOT restored", undo_n,
                chk && chk_n == undo_n && memcmp(chk, undo, undo_n) == 0 ? "identical" : "DIFFERENT");
        free(chk);
    }
    free(undo);
    /* (796) FUN_8c0dcb04: the inventory first, then FUN_8c08feb4 with the
     * saved weapon row's item id -- the pick goes through the bank like a
     * script's API[319].  Older files end before it: weapon unchanged. */
    int32_t w = -1;
    int have_w = ok && fread(&w, 4, 1, f) == 1;
    if (have_w && w >= 0)
        hero_weapon_select_item(hero_weapon_item(w));
    /* (851) FUN_8c0dcb04: DAT_8c15143c = _DAT_8c2d0394. Aeltere Dateien
     * enden davor; dann bleibt das Gitter, wie es ist. */
    uint32_t grid;
    if (have_w && fread(&grid, 4, 1, f) == 1) punch_grid_set(grid);
    if (ok) game_stats_read(f);                          /* (1763) older files end before it: zeros */
    if (ok) {                                            /* (1777) _DAT_8c2e1ab0 = _DAT_8c2cf060; older files: full */
        float hp;
        player_hp_set(fread(&hp, 4, 1, f) == 1 && hp > 0.0f ? hp : player_hp_max());
        /* (1798) FUN_8c0dcb04 0x8c0dcb2e: fldi0 -> 0x8c2e1ab4, the armour
         * pool ctx+0xa0 is empty after a load, like after Continue. */
        const char *e = getenv("HH_LOAD_ARMOUR_OLD");
        if (!(e && e[0] == '1')) player_hp_armour_reset();
    }
    int32_t cam = -1;                                    /* (1793) older files: the level's registered camera */
    if (ok && fread(&cam, 4, 1, f) != 1) cam = -1;
    if (ok) { float p = 0.0f; if (fread(&p, 4, 1, f) != 1) p = 0.0f; skillpoint_hud_restore(p); }   /* (1794) */
    if (ok) inventory_deserialize_second(f);             /* (1795) */
    if (ok) {                                            /* (1809) FUN_8c0dcb04 -> FUN_8c11b972 */
        int nd = document_db_restore_from_flags();
        fprintf(stderr, "[save] %d document(s) unlocked again from flag bank 0x87 (FUN_8c11b972)\n", nd);
    }
    fclose(f);
    if (!ok) { fprintf(stderr, "[save] slot %d unreadable: %s\n", slot + 1, path); return 0; }
    if (!h.scene[0]) return 0;
    save_game_set_ngplus(h.ngplus);                     /* FUN_8c09c6c2 */
    save_game_set_disc(h.disc);                         /* (1672) geladen wird von der Disc des Stands */
    asb_stage_entry_transform(pos, yaw, cam);
    asb_request_level_change(h.scene);
    fprintf(stderr, "[save] slot %d loaded: -> %s at (%.0f, %.0f, %.0f) yaw %.0f, camera %d, '%s', hp %.1f, armour %.1f\n",
            slot + 1, h.scene, pos[0], pos[1], pos[2], yaw, (int)cam, h.caption, player_hp_get(), player_hp_armour());
    return 1;
}

/* ---- H_HUNTER_SYS (683) ---- */
#define SYS_MAGIC "HHSY"
static const char *sys_path(void)
{
    static char p[300];
    snprintf(p, sizeof(p), "%s/H_HUNTER_SYS.sav", SAVE_DIR);
    return p;
}
#define SYS_PATH sys_path()

int save_game_sys_read(unsigned char rec[16])
{
    unsigned char body[0x38]; char magic[4]; uint32_t ver;
    FILE *f = fopen(SYS_PATH, "rb");
    if (!f) return 0;
    int ok = fread(magic, 1, 4, f) == 4 && memcmp(magic, SYS_MAGIC, 4) == 0 &&
             fread(&ver, 4, 1, f) == 1 && ver == 1 &&
             fread(body, 1, sizeof(body), f) == sizeof(body);
    fclose(f);
    if (!ok) { fprintf(stderr, "[save] %s unreadable\n", SYS_PATH); return 0; }
    memcpy(rec, body + 8, 16);
    return 1;
}

int save_game_sys_write(const unsigned char rec[16])
{
    unsigned char body[0x38]; uint32_t ver = 1;
    memset(body, 0, sizeof(body));           /* display centre 0/0, the 8 u32 0 */
    memcpy(body + 8, rec, 16);
    mkdir(SAVE_DIR, 0755);
    FILE *f = fopen(SYS_PATH, "wb");
    if (!f) { fprintf(stderr, "[save] cannot write %s\n", SYS_PATH); return 0; }
    int ok = fwrite(SYS_MAGIC, 1, 4, f) == 4 && fwrite(&ver, 4, 1, f) == 1 &&
             fwrite(body, 1, sizeof(body), f) == sizeof(body);
    fclose(f);
    if (!ok) { remove(SYS_PATH); return 0; }
    fprintf(stderr, "[save] system file written: %s\n", SYS_PATH);
    return 1;
}

/* ---- FUN_8c09c714 ---- */
static void text(const char *font, int x, int y, int align, uint32_t argb, const char *s)
{
    if (!s) return;
    int vw = 640, vh = 480;
    float px, py, sc, w = 0.0f;
    kmyGetDisplayRegionSize(&vw, &vh);
    if (align != PM_ALIGN_L) w = ui_text_measure(font, s);
    pause_menu_place_text(vw, vh, (float)x, (float)y, align, w, &px, &py, &sc);
    ui_text_draw_scaled(font, px, py, sc, argb, s);
}

void save_game_draw_list(int x, int y, int dx, uint32_t colour, int editable, int cursor)
{
    const uint32_t head = 0xff73c5bbu;
    text("Font_Small", x + dx,         y, PM_ALIGN_C, head, locale_table_row("STRING_COLLECTION", 26));
    text("Font_Small", x + dx + 0x84,  y, PM_ALIGN_C, head, locale_table_row("STRING_COLLECTION", 27));
    text("Font_Small", x + dx + 0xf1,  y, PM_ALIGN_C, head, locale_table_row("STRING_COLLECTION", 28));
    text("Font_Small", x + dx + 0x171, y, PM_ALIGN_C, head, locale_table_row("STRING_COLLECTION", 29));
    uint32_t c = editable ? colour : 0xffffffffu;
    int n = 0;
    for (int s = 0; s < SAVE_SLOTS; s++) {
        SaveHeader h;
        if (!save_game_header(s, &h)) continue;
        int ry = y + 0x14 + 0x14 * n;
        uint32_t rc = (n == cursor) ? 0xffffffffu : c;
        char disc[8]; snprintf(disc, sizeof(disc), "%d", h.disc);
        text("Font_Small", x + dx,         ry, PM_ALIGN_C, rc, h.character ? "Angela" : "Jack Wade");
        text("Font_Small", x + dx + 0x84,  ry, PM_ALIGN_C, rc, h.stamp);
        text("Font_Small", x + dx + 0xee,  ry, PM_ALIGN_C, rc, disc);
        text("Font_Small", x + dx + 0x171, ry, PM_ALIGN_C, rc, h.caption[0] ? h.caption : h.scene);
        n++;
    }
    if (n < SAVE_SLOTS && editable)
        text("Font_Small", x + dx, y + 0x14 + 0x14 * n, PM_ALIGN_C, n == cursor ? 0xffffffffu : c,
             locale_table_row("STRING_COLLECTION", 122));
}

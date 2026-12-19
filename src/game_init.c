#include "game.h"
#include "video_mode.h"   /* (1542) */
#include "asb_vm.h"
#include "kamui2.h"
#include "config.h"
#include "camera.h"
#include "paths.h"
#include "shinobi.h"
#include "audio64.h"
#include "positional_audio.h"
#include "sofdec.h"
#include "sg_mwa.h"
#include "ahf_manager.h"
#include "memory.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

// ------------------------------------------------------------------
// Stubs for internal init functions (port progressively)
// ------------------------------------------------------------------

void FUN_8c124640(void *dst, int val, int size) { memset(dst, val, size); }
int  FUN_8c16f14a(int i) { (void)i; return 0; }
void FUN_8c15d8c2(int v) { (void)v; }
void FUN_8c1680f8(void) {}
void FUN_8c169220(int irq, void *handler, uint32_t *out) { (void)irq; (void)handler; *out = (uint32_t)handler; }
void FUN_8c168eb8(void *ta_cfg) { (void)ta_cfg; }
void FUN_8c16a640(uint32_t mode) { (void)mode; }
void FUN_8c16a338(void) {}
void FUN_8c168402(void) {}
void FUN_8c167fa0(void) {}
void FUN_8c16aa3e(uint32_t *display) { (void)display; }

// ------------------------------------------------------------------
// FUN_8c15d744 — system init
// ------------------------------------------------------------------
void game_init_system(uint32_t region, void *work, int work_size)
{
    g_state.sys_flags = 0;
    g_state.language_region = region;

    if (work && work_size) {
        memset(work, 0, (size_t)work_size);
        g_state.sys_flags = 1;
        kdInitSystem(work, work_size);

        // Initialize the block allocator with the system work area
        mem_init(work, work_size);
    }

    for (int i = 0; i < 24; i++) {
        /* FUN_8c16f14a + FUN_8c15d8c2 per entry */
    }

    g_state.screen_width  = 0xc0;
    g_state.screen_height = 0xa0;
}

// ------------------------------------------------------------------
// FUN_8c159ace — Kamui2 render init
// ------------------------------------------------------------------
int game_init_render(uint32_t mode)
{
    g_state.display_mode = mode & 0xffff0000;
    g_state.kamui2_copyright = (void*)"KAMUI2 Copyright (C) NEC Corporation";
    g_state.kamui2_version   = (void*)"16.3.4.0";

    if (g_state.display_mode == 0x10000)
        g_state.fb_size = 0x1000000;   // 640x480 -> 16MB
    else
        g_state.fb_size = 0x800000;    // 320x240 -> 8MB

    kmyInitializeDriver();

    FUN_8c1680f8();
    FUN_8c169220(8,  (void*)0x8c159abc, &g_state.vblank_handler);
    FUN_8c169220(0xb, (void*)0x8c159ac0, &g_state.vsync_handler);
    FUN_8c168eb8((void*)0x8c159ac6);
    FUN_8c16a640(mode);
    FUN_8c16a338();

    g_state.clip_x = 0x28;
    g_state.clip_y = 0xf;
    g_state.clip_other_x = 0;
    g_state.clip_other_y = 0;

    FUN_8c168402();
    kmyConnectInterrupt(0x1e, (void*)0x8c159aa0, 0); // VSync
    kmyConnectInterrupt(0x1a, (void*)0x8c159aae, 0); // VBlank
    FUN_8c167fa0();
    kmyEnableInterrupt(0);
    FUN_8c16aa3e(&g_state.display_reg);
    g_state.clip_other_z = 0;

    return 0;
}

// ------------------------------------------------------------------
// FUN_8c0320dc — audio init
// ------------------------------------------------------------------
int game_init_audio(void *callback, void *ctx, int mode)
{
    (void)ctx;
    g_state.audio_drv_handle = 0;
    a64FileInit();
    acIntInstallCallbackHandler(callback);
    /* loads audio64.drv or midida.drv based on mode */
    return 0;
}

// ------------------------------------------------------------------
// Combined init
// ------------------------------------------------------------------

void game_init(void)
{
    /* (605) 4 MB reichten nicht: FACTORYAREA will 6903 Objekte allein aus
     * seinem `.ASW` (FACTORYAREA_NIGHT 7743), je 584 Byte -- das sind ueber
     * 4,5 MB nur fuer die `GameObject`s, ohne Modelle und Texturen. Die
     * Eintragsgrenze des Allokators riss zuerst (siehe
     * `sdk/include/memory.h`), der Pool waere unmittelbar danach dran
     * gewesen. `mem_peak_bytes()` sagt nach jedem Lauf, wie weit es
     * gekommen ist. */
    static uint8_t sys_work[16 * 1024 * 1024];

    // Config file first, then any --key overrides staged from the command
    // line on top of it (see config_parse_args() in main.c), then the path
    // layer, which every asset lookup from here on resolves through.
    config_load(config_path());
    config_apply_args();
    paths_init();
    /* (1542) the 50/60-Hz choice: DAT_8c149f5c before anything reads it */
    video_set_60hz(g_config.video_hz != 50);

    /* FUN_8c032584 -- die zehn festen Kameras, ohne die dieser Port jede
     * Anforderung von Slot 0 oder 8 absagt (todo.md 543). */
    camera_slots_boot();

    if (g_config.verbose_paths)
        paths_report();

    // Cheap, and the failures it catches are otherwise near-invisible: a
    // missing archive root means no models and no textures, a missing asset
    // root means no collision and no text -- both of which the game starts up
    // and runs through without ever saying so. Reporting only; the port never
    // writes into the data set itself.
    if (g_config.check_assets)
        paths_check();

    /* (1669) Ohne Spieldaten lief der Port stumm weiter: 26 Zeilen
     * "Cannot find AHF file" und ein leeres Fenster, ohne Hinweis, was zu
     * tun ist.  HEADHUNTER.AHF braucht jedes Level; fehlt es, abbrechen. */
    {
        ahf_archive_t *probe = game_ahf_open_file("AHFDATA_HEADHUNTER.AHF");
        if (!probe) {
            fprintf(stderr,
                "\n[headhunter] Keine Spieldaten gefunden (HEADHUNTER.AHF fehlt).\n"
                "  Einmalig installieren, aus den Disc-Abbildern beider Discs:\n"
                "    ./headhunter --install \"Disc 1.gdi\" \"Disc 2.gdi\"   (auch .cue, .chd oder entpackte Ordner)\n"
                "  Das legt install/ neben dem Programm an.  Ein anderer Ort:\n"
                "    install_dir= in headhunter.cfg oder --install-dir <ordner>\n"
                "  Gesuchte Pfade zeigt: ./headhunter --print-config\n\n");
            exit(1);
        }
        ahf_close(probe);
    }

    // Apply config before driver init so window opens at the right size
    kmySetInitialWindowSize(g_config.window_width, g_config.window_height);

    // Order from decompiled analysis:
    game_init_system(0, sys_work, sizeof(sys_work));
    game_init_render(0x10000); // 640x480
    kmySetVsync(g_config.vsync);
    kmySetMaxFPS(g_config.max_fps);
    /* Optional starting value for the texture-filter A/B override, so the
     * comparison can be driven from a script as well as from the T key
     * (0 = per-surface/correct, 1 = force bilinear, 2 = force point). */
    {
        const char *fo = getenv("HH_FILTER_OVERRIDE");
        if (fo) kmySetFilterOverride(atoi(fo));
    }
    a64FileInit();             // SDL audio backend
    pos_audio_init();          // OpenAL 3D positional audio
}

void game_shutdown(void)
{
    /* Dump the CALL_API census before anything is torn down. No-op unless
     * ASB_CENSUS=1 -- see asb_vm.c. */
    asb_census_report();

    // Persist window size and current archive index before exit
    kmyGetDisplayRegionSize(&g_config.window_width, &g_config.window_height);
    g_config.ahf_index = game_get_current_ahf();
    config_save(config_path());

    game_ahf_close();
    kdExitSystem();
}

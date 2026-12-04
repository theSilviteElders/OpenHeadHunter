#ifndef HH_GAME_STATE_H
#define HH_GAME_STATE_H

#include <stdint.h>
#include <stddef.h>

// ------------------------------------------------------------------
// GameState — consolidated global state for the Headhunter PC port.
//
// Ghidra decompiled the Dreamcast binary with globals at fixed
// addresses (_DAT_8c31f088 etc.).  This struct replaces them all.
// Macros map the old names to struct fields so decompiled functions
// can be dropped in with minimal edits.
// ------------------------------------------------------------------

typedef struct {
    // --- System init ---
    uint32_t sys_flags;           // _DAT_8c311da4, _DAT_8c311da0, _DAT_8c311da8
    uint32_t language_region;     // _DAT_8c3122ec
    int32_t  screen_width;       // DAT_8c3122f0
    int32_t  screen_height;      // DAT_8c3122f1

    // --- Kamui2 render subsystem ---
    uint32_t display_mode;        // _DAT_8c31f088  (0x8000=320x240, 0x10000=640x480)
    void    *kamui2_copyright;    // _DAT_8c31f08c
    void    *kamui2_version;      // _DAT_8c31f090

    uint32_t render_flags;        // _DAT_8c31f0d4  (bitfield)
    uint32_t render_state;        // _DAT_8c31f094
    uint32_t render_state2;       // _DAT_8c31f09c
    uint32_t display_mode_reg;    // _DAT_8c31f0a0
    uint32_t display_flags;       // _DAT_8c31f0a4
    uint32_t render_reg0a8;       // _DAT_8c31f0a8
    uint32_t render_timer_bc;     // _DAT_8c31f0bc
    uint32_t render_subcounter;   // _DAT_8c31f0cc
    uint32_t cmd_buf_size;        // _DAT_8c31f888
    uint32_t display_reg;         // _DAT_8c31f85c
    uint32_t display_reg_save;    // _DAT_8c31f858
    uint32_t display_frame;       // _DAT_8c31f878
    uint32_t display_reg_shadow;  // _DAT_8c31f860
    uint32_t frame_count;         // _DAT_8c31f0c8
    uint32_t timer0;              // _DAT_8c31f0c0
    uint32_t vblank_handler;      // _DAT_8c31f9e4
    uint32_t vsync_handler;       // _DAT_8c31f9ec
    uint32_t vsync_flag;          // _DAT_8c31f9e0
    uint32_t vsync_render_flag;   // _DAT_8c31f9dc
    uint32_t int_mask;            // _DAT_8c31f9f0

    // --- Frame buffers ---
    uint32_t fb_size;             // _DAT_8c31f880
    uint32_t fb_handle;           // _DAT_8c31f868
    uint32_t fb_shadow;           // _DAT_8c31f86c
    uint32_t fb_extra1;           // _DAT_8c31f870
    uint32_t fb_extra2;           // _DAT_8c31f874

    // --- Clipping / viewport ---
    int32_t  clip_x;             // _DAT_8c31f9d4
    int32_t  clip_y;             // _DAT_8c31f9d8
    int32_t  clip_other_x;       // _DAT_8c31f9c8
    int32_t  clip_other_y;       // _DAT_8c31f9cc
    int32_t  clip_other_z;       // _DAT_8c31f9d0

    // --- Display config (FUN_8c0ce0d4) ---
    uint32_t dispcfg[4];          // _DAT_8c23fc90..8c23fc9c (viewport transform)
    uint32_t dispcfg2[4];         // _DAT_8c23fca0..8c23fcc8 (misc display state)
    uint32_t dispcfg_aa;          // _DAT_8c23fccc (anti-alias)

    // --- Audio ---
    int32_t  audio_drv_handle;   // DAT_8c148844
    uint32_t audio_buf_ptr;       // _DAT_8c30f720
    uint32_t audio_buf2;          // _DAT_8c30f724
    uint32_t audio_buf3;          // _DAT_8c30f728
    uint32_t audio_buf4;          // _DAT_8c30f72c
    uint32_t audio_buf5;          // _DAT_8c30f730

    // --- Main loop state ---
    uint32_t loop_state;          // _DAT_8c11ed44
    uint32_t loop_timer;          // DAT_8c11ed40

    // --- Render state misc ---
    uint32_t render_mode_flag;     // _DAT_8c320848

    // --- Reserved for future expansion ---
    uint32_t _reserved[63];
} GameState;

// The single instance
extern GameState g_state;

// ------------------------------------------------------------------
// Legacy-address macros — let decompiled code reference _DAT_* names
// that resolve to struct fields.
// ------------------------------------------------------------------

// System
#define _DAT_8c311da4   g_state.sys_flags
#define _DAT_8c311da0   g_state.sys_flags  // overlaps
#define _DAT_8c311da8   g_state.sys_flags
#define _DAT_8c3122ec   g_state.language_region
#define DAT_8c3122f0    g_state.screen_width
#define DAT_8c3122f1    g_state.screen_height

// Render
#define _DAT_8c31f088   g_state.display_mode
#define _DAT_8c31f08c   g_state.kamui2_copyright
#define _DAT_8c31f090   g_state.kamui2_version
#define _DAT_8c31f0d4   g_state.render_flags
#define _DAT_8c31f094   g_state.render_state
#define _DAT_8c31f09c   g_state.render_state2
#define _DAT_8c31f0a0   g_state.display_mode_reg
#define _DAT_8c31f0a4   g_state.display_flags
#define _DAT_8c31f0a8   g_state.render_reg0a8
#define _DAT_8c31f0bc   g_state.render_timer_bc
#define _DAT_8c31f0cc   g_state.render_subcounter
#define _DAT_8c31f888   g_state.cmd_buf_size
#define _DAT_8c31f85c   g_state.display_reg
#define _DAT_8c31f858   g_state.display_reg_save
#define _DAT_8c31f878   g_state.display_frame
#define DAT_8c31f860    g_state.display_reg_shadow
#define _DAT_8c31f0c8   g_state.frame_count
#define _DAT_8c31f0c0   g_state.timer0
#define _DAT_8c31f9e4   g_state.vblank_handler
#define _DAT_8c31f9ec   g_state.vsync_handler
#define _DAT_8c31f9e0   g_state.vsync_flag
#define _DAT_8c31f9dc   g_state.vsync_render_flag
#define _DAT_8c31f9f0   g_state.int_mask

// Frame buffers
#define _DAT_8c31f880   g_state.fb_size
#define _DAT_8c31f868   g_state.fb_handle
#define _DAT_8c31f86c   g_state.fb_shadow
#define _DAT_8c31f870   g_state.fb_extra1
#define _DAT_8c31f874   g_state.fb_extra2

// Clipping
#define _DAT_8c31f9d4   g_state.clip_x
#define _DAT_8c31f9d8   g_state.clip_y
#define _DAT_8c31f9c8   g_state.clip_other_x
#define _DAT_8c31f9cc   g_state.clip_other_y
#define _DAT_8c31f9d0   g_state.clip_other_z

// Display config
#define _DAT_8c23fc90   g_state.dispcfg[0]
#define _DAT_8c23fc94   g_state.dispcfg[1]
#define _DAT_8c23fc98   g_state.dispcfg[2]
#define _DAT_8c23fc9c   g_state.dispcfg[3]
#define _DAT_8c23fca0   g_state.dispcfg2[0]
#define _DAT_8c23fca4   g_state.dispcfg2[1]
#define _DAT_8c23fca8   g_state.dispcfg2[2]
#define _DAT_8c23fccc   g_state.dispcfg_aa

// Audio
#define DAT_8c148844    g_state.audio_drv_handle
#define _DAT_8c30f720   g_state.audio_buf_ptr
#define _DAT_8c30f724   g_state.audio_buf2
#define _DAT_8c30f728   g_state.audio_buf3
#define _DAT_8c30f72c   g_state.audio_buf4
#define _DAT_8c30f730   g_state.audio_buf5

// Main loop
#define _DAT_8c11ed44   g_state.loop_state
#define DAT_8c11ed40    g_state.loop_timer

// Render misc
#define _DAT_8c320848   g_state.render_mode_flag

// TV/region flag (0 = PAL/50Hz, non-zero = NTSC/60Hz)
extern int  DAT_8c149f5c;

// AHF archive globals (standalone — used by decompiled file I/O)
extern int  _DAT_8c147b6c;   // AHF mode flag (1 = use AHF entries)
extern int  DAT_8c147b70;    // file I/O disabled flag (0 = allowed)
extern int *_DAT_8c189b24;
extern int  _DAT_8c189ae8;
extern int  _DAT_8c189b20;
extern int      _DAT_8c189ae0;   // handle ID (0=closed, 1=open)

#endif

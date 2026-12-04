#ifndef HH_GAME_H
#define HH_GAME_H

#include <stdint.h>
#include "game_state.h"

// Init sequence
void game_init(void);
int  game_main_loop(void);  // returns 0 when game exits
void game_shutdown(void);
int  game_get_current_ahf(void);

// Screen flash: triggered by state transitions (API[143]/API[144])
// peak=starting alpha (0..1+), decay=alpha units per second
void level_trigger_flash(float r, float g, float b, float peak, float decay);

// Forward declarations of decompiled game functions (stubs for now)
typedef struct GameScene GameScene; // opaque — defined in game_scene.h later

void FUN_8c11eca4(uint32_t *ctx, void (*callback)(uint32_t*));
int  FUN_8c11fdda(void *a, int b, int c, int d, int e, int f, int g, void *h, int i);
void FUN_8c159fc0(void *a);
void FUN_8c159e20(void *a);
void FUN_8c11ff4c(void *a, float *b);
void FUN_8c0e4006(void);
void FUN_8c15a220(void *a);
void FUN_8c15a3c0(void *a);
void FUN_8c016df8(void);
int  FUN_8c11ec78(void *a, int i);
int  FUN_8c11fe12(void *a, int i);
void FUN_8c11fe2e(void *a, int i, void *buf, int sz, int x, int y);
void FUN_8c15f1a6(void *buf, int sz);
void FUN_8c122784(void *a, void *buf, int sz);
void FUN_8c11e482(void *a);
int  FUN_8c11fef2(void *a);
int  FUN_8c11fed4(void *a);
void FUN_8c11ec14(void *a, int i);

#endif
